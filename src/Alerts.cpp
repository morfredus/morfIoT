/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "Alerts.h"
#include "morfiot/SecretFile.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkDatagram>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUdpSocket>

namespace morfiot {

namespace {
struct Kind {
    const char* key;
    const char* text;
    const char* level;
};
constexpr Kind kKinds[] = {
    {"alarm", "ALARME", "error"},
    {"silent", "ne repond plus", "warning"},
    {"battery", "pile faible", "warning"},
    {"fault", "en defaut", "warning"},
    {"end_of_life", "en fin de vie, a remplacer", "warning"},
};
} // namespace

Alerts::Alerts(std::function<QJsonArray()> devices, QString stateFile, QString url,
               QObject* parent)
    : QObject(parent), m_devices(std::move(devices)), m_stateFile(std::move(stateFile)),
      m_url(std::move(url)), m_fixed(!m_url.isEmpty()),
      m_active(readJsonFile(m_stateFile)), m_nam(new QNetworkAccessManager(this)) {}

void Alerts::start(quint16 beaconPort) {
    if (!m_fixed) {
        m_socket = new QUdpSocket(this);
        if (m_socket->bind(QHostAddress::AnyIPv4, beaconPort,
                           QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
            connect(m_socket, &QUdpSocket::readyRead, this, &Alerts::hear);
        else
            qWarning("morfIoT: ecoute morfBeacon impossible, aucune alerte ne partira");
    }
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this,
            [this]() { check(QDateTime::currentSecsSinceEpoch()); });
    timer->start(5000);
}

void Alerts::hear() {
    while (m_socket->hasPendingDatagrams()) {
        const QNetworkDatagram dg = m_socket->receiveDatagram();
        const QJsonObject o = QJsonDocument::fromJson(dg.data()).object();
        const int port = o.value("status_port").toInt();
        if (o.value("proto").toString() != QLatin1String("morfbeacon/1") || port <= 0
            || port > 65535
            || !o.value("capabilities").toArray().contains(QJsonValue("notification")))
            continue;
        QString ip = dg.senderAddress().toString();
        if (ip.startsWith(QLatin1String("::ffff:")))
            ip = ip.mid(7);
        m_url = QStringLiteral("http://%1:%2").arg(ip).arg(port);
    }
}

void Alerts::check(qint64 now) {
    if (m_sending)
        return;
    QJsonObject next = m_active;
    QStringList lines;
    QString level = QStringLiteral("success");
    for (const QJsonValue value : m_devices()) {
        const QJsonObject d = value.toObject();
        // Capteurs seulement : une lampe coupee au mur n'est pas une panne.
        if (!d.value("capabilities").toArray().contains(QJsonValue("sensor")))
            continue;
        const QString ref = d.value("ref").toString();
        const bool reachable = d.value("reachable").toBool();
        const QJsonObject s = d.value("state").toObject();
        const QJsonArray before = m_active.value(ref).toArray();

        if (reachable)
            m_silentSince.remove(ref);
        else if (!m_silentSince.contains(ref))
            m_silentSince.insert(ref, now);

        QHash<QString, bool> on;
        on["silent"] = !reachable && (now - m_silentSince.value(ref) >= kSilence
                                      || before.contains(QJsonValue("silent")));
        if (reachable) {
            on["alarm"] = s.value("alarm").toBool();
            // Cloud X-Sense : niveau de 0 a 3 ; local : drapeau.
            on["battery"] = s.value("battery_low").toBool()
                            || (s.contains("battery_level") && !s.contains("battery_low")
                                && s.value("battery_level").toInt() <= 1);
            on["fault"] = s.value("fault").toBool();
            on["end_of_life"] = s.value("end_of_life").toBool();
        }

        QString where = d.value("name").toString();
        if (!d.value("room").toString().isEmpty())
            where += QStringLiteral(" (") + d.value("room").toString() + u')';
        QJsonArray after;
        for (const Kind& k : kKinds) {
            const bool was = before.contains(QJsonValue(k.key));
            // Injoignable : rien de neuf sur ce qui avait ete signale.
            const bool is = on.contains(k.key) ? on.value(k.key) : was;
            if (is)
                after.append(k.key);
            if (is && !was) {
                lines << where + QStringLiteral(" : ") + k.text;
                if (QLatin1String(k.level) == QLatin1String("error")
                    || level == QLatin1String("success"))
                    level = k.level;
            } else if (was && !is && QLatin1String(k.key) == QLatin1String("alarm")) {
                lines << where + QStringLiteral(" : fin d'alarme");
            }
        }
        if (after.isEmpty())
            next.remove(ref);
        else
            next[ref] = after;
    }
    if (next == m_active)
        return;
    if (lines.isEmpty()) {   // une condition levee sans message : la retenir suffit
        m_active = next;
        writeSecretFile(m_stateFile, m_active);
        return;
    }
    if (m_url.isEmpty())
        return;              // pas de morfNotify : reessayer au prochain passage

    QNetworkRequest req{QUrl(m_url + QStringLiteral("/notify"))};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setTransferTimeout(8000);
    const QJsonObject body{{"title", "morfIoT"}, {"message", lines.join(u'\n')},
                           {"level", level}};
    m_sending = true;
    QNetworkReply* reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, next]() {
        reply->deleteLater();
        m_sending = false;
        if (reply->error() != QNetworkReply::NoError) {
            qWarning("morfIoT: alerte non remise a morfNotify : %s",
                     qPrintable(reply->errorString()));
            return;   // m_active inchange : l'alerte sera renvoyee
        }
        m_active = next;
        writeSecretFile(m_stateFile, m_active);
    });
}

} // namespace morfiot
