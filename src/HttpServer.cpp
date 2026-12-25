/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "morfiot/HttpServer.h"
#include "morfiot/OriginCheck.h"
#include "morfiot/SelfDescription.h"
#include "morfiot/Version.h"
#include "morfbeacon/PortAllocator.h"

#include <QDateTime>
#include <QFile>
#include <QHostInfo>
#include <QJsonDocument>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace morfiot {

namespace {
constexpr int kMaxRequestBytes = 262144;   // un devices.json de tinytuya y tient

int contentLength(const QByteArray& headers) {
    return headerValue(headers, "content-length").toInt();
}

QByteArray reason(int code) {
    switch (code) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    default:  return "Error";
    }
}

// Code HTTP d'un refus, a partir du code d'erreur stable.
int statusFor(const QString& error) {
    if (error.startsWith(QLatin1String("unknown_")))
        return 404;
    if (error == QLatin1String("already_registered"))
        return 409;
    if (error == QLatin1String("unsupported_capability") || error == QLatin1String("out_of_range")
        || error.startsWith(QLatin1String("missing_")) || error.startsWith(QLatin1String("invalid_")))
        return 400;
    return 502;   // l'appareil ou le service du fabricant n'a pas suivi
}
} // namespace

HttpServer::HttpServer(ServiceConfig config, Hub* hub, QString portMemory, QObject* parent)
    : QObject(parent), m_config(std::move(config)), m_hub(hub),
      m_portMemory(std::move(portMemory)), m_server(new QTcpServer(this)) {
    connect(m_server, &QTcpServer::newConnection, this, [this]() {
        while (m_server->hasPendingConnections()) {
            QTcpSocket* sock = m_server->nextPendingConnection();
            connect(sock, &QTcpSocket::readyRead, this, [this, sock]() { onSocketReadyRead(sock); });
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        }
    });
}

bool HttpServer::start() {
    if (m_config.httpPort == 0)
        return false;
    m_uptime.start();
    QHostAddress addr(m_config.bindAddress);
    if (addr.isNull())
        addr = QHostAddress(QHostAddress::AnyIPv4);
    return morfbeacon::listenPreferred(*m_server, addr, m_config.httpPort, m_portMemory);
}

void    HttpServer::stop()       { m_server->close(); }
quint16 HttpServer::port() const { return m_server->isListening() ? m_server->serverPort() : 0; }

void HttpServer::onSocketReadyRead(QTcpSocket* sock) {
    if (sock->property("served").toBool()) {
        sock->readAll();
        return;
    }
    QByteArray buf = sock->property("buf").toByteArray();
    buf += sock->readAll();
    if (buf.size() > kMaxRequestBytes) {
        sock->abort();
        return;
    }
    const int headerEnd = buf.indexOf("\r\n\r\n");
    const QByteArray headers = buf.left(headerEnd);
    const int needed = headerEnd < 0 ? 0 : contentLength(headers);
    if (headerEnd < 0 || buf.size() - headerEnd - 4 < needed) {
        sock->setProperty("buf", buf);
        return;
    }
    sock->setProperty("buf", QByteArray());
    sock->setProperty("served", true);

    const QList<QByteArray> parts = buf.left(buf.indexOf("\r\n")).split(' ');
    const QByteArray method = parts.value(0);
    const bool write = method != "GET" && method != "HEAD";
    if (isCrossOriginWrite(method, headers)
        || (write && !isLocalHostHeader(headerValue(headers, "host"))))
        return json(sock, 403, {{"error", "cross_origin_forbidden"}});
    route(sock, method, parts.value(1), buf.mid(headerEnd + 4, needed));
}

Hub::Done HttpServer::replyLater(QTcpSocket* sock) {
    const QPointer<QTcpSocket> guard(sock);
    return [this, guard](const Result& r) {
        if (r.ok) {
            QJsonObject o = r.data;
            o["ok"] = true;
            json(guard, 200, o);
        } else {
            json(guard, statusFor(r.error), {{"ok", false}, {"error", r.error}});
        }
    };
}

void HttpServer::route(QTcpSocket* sock, const QByteArray& method, const QByteArray& target,
                       const QByteArray& body) {
    const QUrl url = QUrl::fromEncoded(target);
    const QString path = url.path();
    const QUrlQuery query(url);
    const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);

    QJsonObject request;
    if (!body.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject())
            return json(sock, 400, {{"error", "invalid_json"}});
        request = doc.object();
    }
    auto outcome = [&](const QString& error, const QJsonObject& ok) {
        if (error.isEmpty())
            json(sock, 200, ok);
        else
            json(sock, statusFor(error), {{"error", error}});
    };
    const bool get = method == "GET";

    if (get) {
        const QHash<QString, QPair<QString, QByteArray>> assets{
            {"/", {":/web/index.html", "text/html"}},
            {"/app.js", {":/web/app.js", "text/javascript"}},
            {"/styles.css", {":/web/styles.css", "text/css"}},
            {"/live.html", {":/web/live.html", "text/html"}},
            {"/live.js", {":/web/live.js", "text/javascript"}}};
        if (assets.contains(path)) {
            QFile f(assets[path].first);
            if (f.open(QIODevice::ReadOnly))
                return send(sock, 200, assets[path].second + "; charset=utf-8", f.readAll());
        }
        if (path == "/healthz")
            return json(sock, 200, {{"status", "ok"}});
        if (path == "/status")
            return json(sock, 200, statusJson());
    }

    if (parts.value(0) != "api" || parts.value(1) != "v1")
        return json(sock, 404, {{"error", "not_found"}});
    const QString resource = parts.value(2), id = parts.value(3), action = parts.value(4);

    if (resource == "devices" && parts.size() == 3) {
        if (get)
            return json(sock, 200, {{"devices", m_hub->devicesJson(query.queryItemValue("room", QUrl::FullyDecoded),
                                                                  query.queryItemValue("capability"))}});
        if (method == "POST") {
            QString ref;
            const QString error = m_hub->addDevice(request, &ref);
            return outcome(error, {{"ref", ref}});
        }
    } else if (resource == "devices" && parts.size() == 4) {
        if (get) {
            const Device* d = m_hub->find(id);
            return d ? json(sock, 200, d->publicJson()) : json(sock, 404, {{"error", "unknown_device"}});
        }
        if (method == "PATCH")
            return outcome(m_hub->updateDevice(id, request), {{"ok", true}});
        if (method == "DELETE")
            return outcome(m_hub->removeDevice(id), {{"ok", true}});
    } else if (resource == "devices" && action == "commands" && method == "POST") {
        return m_hub->command(id, request.value("capability").toString(), request.value("value"),
                              replyLater(sock));
    } else if (resource == "devices" && action == "live" && method == "POST") {
        return m_hub->live(id, replyLater(sock));
    } else if (resource == "events" && get) {
        return json(sock, 200, m_hub->eventsSince(query.queryItemValue("since").toLongLong()));
    } else if (resource == "integrations" && parts.size() == 3 && get) {
        return m_hub->integrationsStatus(replyLater(sock));
    } else if (resource == "integrations" && action == "setup" && method == "POST") {
        return m_hub->setup(id, request, replyLater(sock));
    } else if (resource == "integrations" && action == "discover" && method == "POST") {
        return m_hub->discover(id, replyLater(sock));
    } else {
        return json(sock, 404, {{"error", "not_found"}});
    }
    json(sock, 405, {{"error", "method_not_allowed"}});
}

QJsonObject HttpServer::statusJson() const {
    QJsonObject o{{"app", m_config.appName},
                  {"host", QHostInfo::localHostName()},
                  {"version", morfiot::version()},
                  {"proto", QString::fromLatin1(morfiot::kProtocol)},
                  {"state", m_hub->state()},
                  {"uptime_s", double(m_uptime.elapsed() / 1000)},
                  {"ts", double(QDateTime::currentSecsSinceEpoch())},
                  {"metrics", m_hub->metrics()}};
    morfbeacon::PresenceConfig self;
    fillAnnouncedDetail(self);
    const QJsonObject detail = morfbeacon::describeService(self, port());
    for (auto it = detail.constBegin(); it != detail.constEnd(); ++it)
        o[it.key()] = it.value();
    return o;
}

void HttpServer::json(QPointer<QTcpSocket> sock, int code, const QJsonObject& body) {
    if (sock)   // le client a pu partir pendant qu'un appareil repondait
        send(sock, code, "application/json; charset=utf-8",
             QJsonDocument(body).toJson(QJsonDocument::Compact));
}

// Pas d'Access-Control-Allow-Origin : l'etat de la maison n'a pas a etre lisible
// par une page web tierce. Les clients natifs et la page servie ici s'en passent.
void HttpServer::send(QTcpSocket* sock, int code, const QByteArray& type, const QByteArray& body) {
    sock->write("HTTP/1.1 " + QByteArray::number(code) + " " + reason(code)
                + "\r\nContent-Type: " + type
                + "\r\nContent-Length: " + QByteArray::number(body.size())
                + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff"
                + "\r\nConnection: close\r\n\r\n" + body);
    sock->flush();
    sock->disconnectFromHost();
    QTimer::singleShot(10000, sock, [sock]() {
        if (sock->state() != QAbstractSocket::UnconnectedState)
            sock->abort();
    });
}

} // namespace morfiot
