/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "tado/TadoIntegration.h"
#include "morfiot/SecretFile.h"

#include <QDateTime>
#include <QJsonArray>
#include <QUrlQuery>

namespace morfiot {

namespace {
// Identifiant public de l'application "appareil" de Tado, le meme pour tous.
const QByteArray kClientId = "1bb50063-6b0c-4d11-bd99-387f4a91cc46";

QJsonObject object(const HttpReply& r) { return QJsonDocument::fromJson(r.body).object(); }
}

TadoIntegration::TadoIntegration(QString stateFile, QString authBase, QString apiBase,
                                 QString hopsBase, QObject* parent)
    : Integration(parent), m_stateFile(std::move(stateFile)), m_authBase(std::move(authBase)),
      m_apiBase(std::move(apiBase)),
      m_hopsBase(std::move(hopsBase)) {
    const QJsonObject s = readJsonFile(m_stateFile);
    m_refresh = s.value("refresh_token").toString();
    m_home = s.value("home").toInt();
    m_lineX = s.value("line_x").toInt(-1);
}

bool TadoIntegration::save() const {
    return writeSecretFile(m_stateFile,
                           {{"refresh_token", m_refresh}, {"home", m_home}, {"line_x", m_lineX}});
}

bool TadoIntegration::isLineX() {
    if (m_lineX < 0) {
        const HttpReply r = api("GET", m_apiBase + QStringLiteral("/homes/%1").arg(m_home));
        if (r.status == 200) {
            m_lineX = object(r).value("generation").toString() == QLatin1String("LINE_X") ? 1 : 0;
            save();
        }
    }
    return m_lineX == 1;
}

HttpReply TadoIntegration::token(const QByteArray& form) {
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(m_authBase + "/token")};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    return httpCall(*m_nam, "POST", req, "client_id=" + kClientId + "&" + form);
}

// Le jeton de renouvellement TOURNE a chaque usage : l'ecrire aussitot, sinon un
// redemarrage oblige a reappairer.
bool TadoIntegration::remember(const QJsonObject& tokens) {
    m_access = tokens.value("access_token").toString();
    m_refresh = tokens.value("refresh_token").toString(m_refresh);
    m_accessUntil = QDateTime::currentSecsSinceEpoch() + tokens.value("expires_in").toInt(600) - 30;
    return save();
}

HttpReply TadoIntegration::api(const QByteArray& method, const QString& url,
                               const QByteArray& body) {
    if (m_refresh.isEmpty())
        return {0, {}, QStringLiteral("compte Tado non relie"), {}};
    if (m_access.isEmpty() || QDateTime::currentSecsSinceEpoch() >= m_accessUntil) {
        const HttpReply r = token("grant_type=refresh_token&refresh_token="
                                  + QUrl::toPercentEncoding(m_refresh));
        if (r.status != 200)
            return {r.status, {}, QStringLiteral("session Tado refusee : relier a nouveau le compte"), {}};
        remember(object(r));
    }
    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("Authorization", "Bearer " + m_access.toLatin1());
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json;charset=UTF-8");
    HttpReply r = httpCall(*m_nam, method, req, body);
    if (r.status == 429)
        r.error = QStringLiteral("quota Tado epuise pour aujourd'hui");
    return r;
}

// setup({})                 demarre la liaison : rend l'adresse a ouvrir
// setup({"action":"poll"})  a appeler une fois l'autorisation donnee
Result TadoIntegration::setup(const QJsonObject& request) {
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    if (request.value("action").toString() != QLatin1String("poll")) {
        QNetworkRequest req{QUrl(m_authBase + "/device_authorize")};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
        const HttpReply r = httpCall(*m_nam, "POST", req,
                                     "client_id=" + kClientId + "&scope=offline_access");
        const QJsonObject o = object(r);
        m_deviceCode = o.value("device_code").toString();
        if (m_deviceCode.isEmpty())
            return Result::fail(r.error.isEmpty() ? QStringLiteral("reponse Tado inattendue") : r.error);
        return {true, {}, {{"url", o.value("verification_uri_complete")},
                           {"code", o.value("user_code")}}};
    }
    if (m_deviceCode.isEmpty())
        return Result::fail(QStringLiteral("aucune liaison en cours"));
    const HttpReply r = token("grant_type=urn:ietf:params:oauth:grant-type:device_code&device_code="
                              + QUrl::toPercentEncoding(m_deviceCode));
    if (r.status != 200)
        return Result::fail(object(r).value("error").toString() == QLatin1String("authorization_pending")
                                ? QStringLiteral("autorisation pas encore donnee")
                                : QStringLiteral("liaison refusee, recommencer"));
    m_deviceCode.clear();
    remember(object(r));
    const QJsonObject me = object(api("GET", m_apiBase + "/me"));
    m_home = me.value("homes").toArray().first().toObject().value("id").toInt();
    if (m_home == 0)
        return Result::fail(QStringLiteral("aucune maison sur ce compte Tado"));
    m_lineX = -1;   // le nouveau compte peut etre d'une autre gamme
    if (!save())
        return Result::fail(QStringLiteral("session non enregistree : dossier d'etat en lecture seule ?"));
    return {true, {}, {{"linked", true}}};
}

Result TadoIntegration::status() const {
    return {true, {}, {{"configured", !m_refresh.isEmpty() && m_home != 0}}};
}

QVector<Found> TadoIntegration::discover(QString* error) {
    QVector<Found> out;
    const bool x = isLineX();
    const HttpReply r = api("GET", x ? m_hopsBase + QStringLiteral("/homes/%1/rooms").arg(m_home)
                                     : m_apiBase + QStringLiteral("/homes/%1/zones").arg(m_home));
    if (r.status != 200) {
        *error = r.error;
        return out;
    }
    for (const QJsonValue v : QJsonDocument::fromJson(r.body).array()) {
        const QJsonObject z = v.toObject();
        if (!x && z.value("type").toString() != QLatin1String("HEATING"))
            continue;
        out.push_back({QString::number(z.value("id").toInt()), z.value("name").toString(),
                       QStringLiteral("thermostat"),
                       {QStringLiteral("thermostat"), QStringLiteral("sensor")}, {}});
    }
    return out;
}

QHash<QString, Reading> TadoIntegration::read(const QVector<Device>& devices) {
    const bool x = isLineX();
    const HttpReply reply =
        api("GET", x ? m_hopsBase + QStringLiteral("/homes/%1/rooms").arg(m_home)
                     : m_apiBase + QStringLiteral("/homes/%1/zoneStates").arg(m_home));
    // Tado X rend une liste de pieces, V3 un objet indexe par zone.
    QJsonObject zones = object(reply).value("zoneStates").toObject();
    for (const QJsonValue v : QJsonDocument::fromJson(reply.body).array()) {
        const QJsonObject room = v.toObject();
        zones.insert(QString::number(room.value("id").toInt()), room);
    }
    // V3 nomme les temperatures "celsius", Tado X "value".
    const QString degrees = x ? QStringLiteral("value") : QStringLiteral("celsius");
    QHash<QString, Reading> out;
    for (const Device& d : devices) {
        Reading r;
        const QJsonObject z = zones.value(d.nativeId).toObject();
        if (z.isEmpty()) {
            r.error = reply.error.isEmpty() ? QStringLiteral("zone inconnue") : reply.error;
        } else {
            r.ok = true;
            const QJsonObject sensors = z.value("sensorDataPoints").toObject();
            const QJsonObject setting = z.value("setting").toObject();
            const QJsonValue temperature = sensors.value("insideTemperature").toObject().value(degrees);
            if (temperature.isDouble())
                r.state["temperature"] = temperature;
            const QJsonValue humidity = sensors.value("humidity").toObject().value("percentage");
            if (humidity.isDouble())
                r.state["humidity"] = humidity;
            const QJsonValue target = setting.value("temperature").toObject().value(degrees);
            if (target.isDouble())
                r.state["target"] = target;
            r.state["on"] = setting.value("power").toString() == QLatin1String("ON");
            const bool manual = x ? z.value("manualControlTermination").isObject()
                                  : z.value("overlayType").isString();
            r.state["mode"] = manual ? "manual" : "schedule";
            r.state["heating"] = (x ? z : z.value("activityDataPoints").toObject())
                                     .value("heatingPower").toObject().value("percentage");
        }
        out.insert(d.id, r);
    }
    return out;
}

Result TadoIntegration::execute(const Device& d, const QString&, const QJsonValue& value) {
    const bool x = isLineX();
    const QString zone =
        (x ? m_hopsBase + QStringLiteral("/homes/%1/rooms/%2")
           : m_apiBase + QStringLiteral("/homes/%1/zones/%2"))
            .arg(m_home).arg(d.nativeId.toInt());
    HttpReply r;
    if (value.isNull()) {   // retour au programme
        r = x ? api("POST", zone + "/resumeSchedule") : api("DELETE", zone + "/overlay");
    } else {
        QJsonObject setting{{"power", "ON"},
                            {"temperature", QJsonObject{{x ? "value" : "celsius", value.toDouble()}}}};
        if (!x)
            setting["type"] = "HEATING";
        const QJsonObject body{
            {"setting", setting},
            {"termination", QJsonObject{{x ? "type" : "typeSkillBasedApp", "NEXT_TIME_BLOCK"}}}};
        r = api(x ? "POST" : "PUT", zone + (x ? "/manualControl" : "/overlay"),
                QJsonDocument(body).toJson(QJsonDocument::Compact));
    }
    if (r.status < 200 || r.status >= 300)
        return Result::fail(r.error.isEmpty() ? QStringLiteral("commande refusee par Tado") : r.error);
    return {};
}

} // namespace morfiot
