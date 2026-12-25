/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Cameras X-Sense : derniere vignette et mouvements detectes. Elles ne passent
 * pas par l'API des capteurs mais par le service video de l'application, avec un
 * jeton que X-Sense delivre a la session deja ouverte. Aucun de ces appels ne
 * reveille une camera. Pas de direct.
 */

#include "xsense/XSenseIntegration.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <algorithm>

namespace morfiot {

namespace {

qint64 epoch() { return QDateTime::currentSecsSinceEpoch(); }

QByteArray compact(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

QString text(const QJsonValue& v) {
    return v.isString() ? v.toString() : v.isDouble() ? QString::number(qint64(v.toDouble()))
                                                      : QString();
}

// Secondes, que le service donne des secondes ou des millisecondes.
qint64 seconds(const QJsonValue& v) {
    const qint64 n = text(v).toLongLong();
    return n > 100000000000LL ? n / 1000 : n;
}

QJsonArray list(const QJsonObject& data) {
    const QJsonObject inner = data.value("data").toObject();
    return (inner.isEmpty() ? data : inner).value("list").toArray();
}

} // namespace

// Jeton video d'une region ("EU", "US"...), garde jusqu'a son refus.
bool XSenseIntegration::cameraToken(const QString& node, QString* error) {
    if (m_cameraTokens.contains(node))
        return true;
    if (m_app != QLatin1String("1400")) {
        *error = QStringLiteral("cameras X-Sense : relier de nouveau le compte");
        return false;
    }
    if (!session(error))
        return false;
    const QString language = QStringLiteral("fr");
    const QByteArray signedText = (m_email + node + language).toUtf8();
    const QJsonObject body{
        {"userName", m_email}, {"nodeType", node}, {"language", language},
        {"mac", QString::fromLatin1(QCryptographicHash::hash(signedText + m_clientSecret,
                                                             QCryptographicHash::Md5).toHex())},
        {"bizCode", "C10101"}, {"appCode", "1400"}, {"appVersion", "v1.40.0_20260612"},
        {"clientType", "2"}};
    QNetworkRequest req{QUrl(m_ipcBase + "/ipc")};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", m_access.toLatin1());
    const HttpReply r = send("POST", req, compact(body));
    const QJsonObject o = QJsonDocument::fromJson(r.body).object();
    const QJsonObject data = o.value("reData").toObject();
    if (text(o.value("reCode")) != QLatin1String("200") || data.value("token").toString().isEmpty()) {
        *error = QStringLiteral("cameras X-Sense : ")
                 + (o.contains("reMsg") ? o.value("reMsg").toString()
                    : r.error.isEmpty() ? QStringLiteral("jeton refuse") : r.error);
        return false;
    }
    m_cameraTokens.insert(node, {data.value("token").toString(), text(data.value("countryNo")),
                                 data.value("language").toString(language)});
    return true;
}

QJsonObject XSenseIntegration::cameraCall(const QString& node, const QString& endpoint,
                                          QJsonObject body, QString* error) {
    // Deux essais : un jeton perime est redemande une fois.
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!cameraToken(node, error))
            return {};
        const CameraToken token = m_cameraTokens.value(node);
        body["countryNo"] = token.country;
        body["language"] = token.language;
        body["app"] = QJsonObject{
            {"appName", "VicoHome"}, {"appType", "Android"}, {"bundle", "com.ai.vicoo"},
            {"channelId", 1000}, {"countlyId", "b940908f19b8e858"}, {"tenantId", "guard"},
            {"version", 200700500}, {"versionName", "2.7.5"}};
        const QString base = !m_addxBase.isEmpty() ? m_addxBase
                             : node == QLatin1String("EU") ? QStringLiteral("https://api-eu.vicohome.io")
                             : node == QLatin1String("CN") ? QStringLiteral("https://api.addx.live")
                                                           : QStringLiteral("https://api-us.vicohome.io");
        QNetworkRequest req{QUrl(base + endpoint)};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        req.setRawHeader("Authorization", token.value.toLatin1());
        const HttpReply r = send("POST", req, compact(body));
        const QJsonObject o = QJsonDocument::fromJson(r.body).object();
        const int result = o.value("result").toInt();
        if (r.status == 200 && result == 0)
            return o.value("data").toObject();
        *error = QStringLiteral("cameras X-Sense : ")
                 + (o.contains("msg") ? o.value("msg").toString()
                    : r.error.isEmpty() ? QStringLiteral("reponse inattendue") : r.error);
        if (r.status != 401 && r.status != 403 && result != -1024)
            break;
        m_cameraTokens.remove(node);
    }
    return {};
}

Result XSenseIntegration::execute(const Device& device, const QString& capability,
                                  const QJsonValue&) {
    if (capability != QLatin1String("live") || !device.params.value("camera").toBool())
        return Result::fail(QStringLiteral("capteur en lecture seule"));
    const QString node = device.params.value("node").toString();
    QString ignored;   // reveil facultatif : le ticket dira si la camera repond
    cameraCall(node, QStringLiteral("/device/wakeupDevice"),
               {{"serialNumber", device.nativeId}}, &ignored);
    QString error;
    QJsonObject ticket = cameraCall(node, QStringLiteral("/device/getWebrtcTicket"),
                                    {{"serialNumber", device.nativeId},
                                     {"verifyDormancyStatus", true}}, &error);
    if (ticket.value("signalServer").toString().isEmpty())
        return Result::fail(error.isEmpty() ? QStringLiteral("cameras X-Sense : pas de ticket")
                                            : error);
    // Ne transmettre a la page que ce qu'il lui faut : la reponse porte aussi un
    // jeton d'acces au compte video, qui ne doit pas sortir de morfIoT.
    QJsonObject needed{{"serialNumber", device.nativeId}};
    for (const char* key : {"signalServer", "groupId", "role", "id", "traceId", "time", "sign",
                            "iceServer"})
        needed[QLatin1String(key)] = ticket.value(QLatin1String(key));
    return {true, {}, needed};
}

void XSenseIntegration::findCameras(const QStringList& nodes, QVector<Found>* out) {
    for (const QString& node : nodes) {
        QString error;
        const QJsonObject data =
            cameraCall(node, QStringLiteral("/device/listuserdevices"), {}, &error);
        const QJsonArray devices = list(data);
        // Sans donnee personnelle : de quoi comprendre une liste vide.
        qInfo("morfIoT: cameras X-Sense (%s) : %d, champs recus : %s", qPrintable(node),
              int(devices.size()), qPrintable(data.keys().join(u',')));
        // Les capteurs restent decouverts meme si la partie video refuse.
        if (!error.isEmpty())
            qWarning("morfIoT: %s", qPrintable(error));
        for (const QJsonValue v : devices) {
            const QJsonObject d = v.toObject();
            const QString sn = d.value("serialNumber").toString();
            if (sn.isEmpty())
                continue;
            QString name = d.value("deviceName").toString();
            if (name.isEmpty())
                name = QStringLiteral("Camera ") + sn.right(4);
            out->push_back({sn, name, QStringLiteral("camera"),
                            {QStringLiteral("sensor"), QStringLiteral("camera")},
                            {{"camera", true}, {"node", node}}});
        }
    }
}

void XSenseIntegration::readCameras(const QVector<Device>& cameras, QHash<QString, Reading>* out) {
    QHash<QString, QJsonArray> lists;
    QHash<QString, QJsonArray> pushes;
    QHash<QString, QString> errors;
    for (const Device& camera : cameras) {
        const QString node = camera.params.value("node").toString();
        if (!lists.contains(node)) {
            QString error;
            lists.insert(node, list(cameraCall(node, QStringLiteral("/device/listuserdevices"), {},
                                               &error)));
            errors.insert(node, error);
        }
        QJsonObject info;
        for (const QJsonValue v : lists.value(node))
            if (v.toObject().value("serialNumber").toString() == camera.nativeId)
                info = v.toObject();

        Reading r;
        if (info.isEmpty()) {
            r.error = errors.value(node).isEmpty() ? QStringLiteral("camera absente du compte")
                                                   : errors.value(node);
        } else if (info.contains("online") && text(info.value("online")) != QLatin1String("1")) {
            r.error = QStringLiteral("camera hors ligne");
        } else {
            r.ok = true;
            bool number = false;
            const int battery = text(info.value("batteryLevel")).toInt(&number);
            if (number && battery >= 0) {
                r.state["battery_percent"] = battery;
                r.state["battery_low"] = battery < 20;
            }
            QString image = info.value("thumbImgUrl").toString();
            qint64 imageTime = seconds(info.value("thumbImgTime"));

            // Derniere image poussee par la camera, parfois plus recente que la vignette.
            if (!pushes.contains(node)) {
                QString ignored;   // facultatif : la vignette reste en repli
                pushes.insert(node, list(cameraCall(node, QStringLiteral("/device/devicePushImage"),
                                                    {}, &ignored)));
            }
            for (const QJsonValue v : pushes.value(node)) {
                const QJsonObject p = v.toObject();
                const qint64 when = seconds(p.value("lastPushTime"));
                const QString url = p.value("lastPushImageUrl").toString();
                if (p.value("serialNumber").toString() == camera.nativeId && when >= imageTime
                    && !url.isEmpty()) {
                    image = url;
                    imageTime = when;
                }
            }

            QString error;
            QString eventImage;
            qint64 eventTime = 0;
            const QJsonArray events = list(cameraCall(
                node, QStringLiteral("/library/newselectlibrary/event"),
                {{"startTimestamp", double(epoch() - 86400)}, {"endTimestamp", double(epoch())},
                 {"from", 0}, {"to", 50}, {"marked", 0}, {"tags", QJsonArray{}},
                 {"serialNumber", QJsonArray{camera.nativeId}}},
                &error));
            qint64 last = 0;
            int count = 0;
            for (const QJsonValue v : events) {
                const QJsonObject e = v.toObject();
                if (e.value("serialNumber").toString() != camera.nativeId)
                    continue;
                ++count;
                qint64 when = seconds(e.value("timestamp"));
                if (!when)
                    when = seconds(e.value("startTime"));
                const QString url = e.value("imageUrl").toString();
                if (when >= eventTime && url.startsWith(QLatin1String("http"))) {
                    eventImage = url;
                    eventTime = when;
                }
                if (when < last)
                    continue;
                last = when;
                const QString kind = e.contains("videoEvent") ? e.value("videoEvent").toString()
                                                              : e.value("tags").toString();
                r.state["motion"] = kind;
            }
            if (!eventImage.isEmpty()) {
                r.state["event_image"] = eventImage;
                r.state["event_image_time"] = double(eventTime);
                if (eventTime >= imageTime) {
                    image = eventImage;
                    imageTime = eventTime;
                }
            }
            if (error.isEmpty())
                r.state["motion_count"] = count;   // sur 24 h, 50 au plus
            if (last)
                r.state["motion_time"] = double(last);
            // Adresse signee et temporaire, chargee directement par le navigateur.
            if (image.startsWith(QLatin1String("http")))
                r.state["image"] = image;
            if (imageTime)
                r.state["image_time"] = double(imageTime);
        }
        out->insert(camera.id, r);
    }
}

} // namespace morfiot
