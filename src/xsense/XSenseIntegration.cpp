/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "xsense/XSenseIntegration.h"
#include "xsense/XSenseCrypto.h"
#include "morfiot/SecretFile.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QUrl>

namespace morfiot {

namespace {

qint64 epoch() { return QDateTime::currentSecsSinceEpoch(); }

QByteArray compact(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

// Les valeurs arrivent tantot en texte, tantot en nombre.
QString text(const QJsonValue& v) {
    return v.isString() ? v.toString() : v.isDouble() ? QString::number(v.toDouble()) : QString();
}

Reading translate(QJsonObject values, const QString& type) {
    const QJsonObject status = values.value("status").toObject();
    for (auto it = status.constBegin(); it != status.constEnd(); ++it)
        values.insert(it.key(), it.value());

    Reading r;
    if (text(values.value("online")) == QLatin1String("0")) {
        r.error = QStringLiteral("capteur hors ligne");
        return r;
    }
    r.ok = true;
    // Les thermometres abregent les noms de champs en une lettre.
    const bool thermometer = type.startsWith(QLatin1String("STH"));
    auto field = [&](const char* name, const char* letter) {
        return text(values.value(thermometer && values.contains(letter) ? letter : name));
    };
    auto number = [&](const QString& raw, const char* key) {
        bool ok = false;
        const double v = raw.toDouble(&ok);
        if (ok)
            r.state[key] = v;
    };
    const QString alarm = field("alarmStatus", "a");
    if (!alarm.isEmpty())
        r.state["alarm"] = alarm == QLatin1String("1");
    number(field("temperature", "b"), "temperature");
    number(field("humidity", "c"), "humidity");
    number(text(values.value("coPpm")), "co_ppm");
    number(text(values.value("batInfo")), "battery_level");   // 0 (vide) a 3 (pleine)
    if (values.contains("isLifeEnd"))
        r.state["end_of_life"] = text(values.value("isLifeEnd")) == QLatin1String("1");
    return r;
}

// Nom de "l'objet" chez Amazon pour une station.
QString thingName(const QString& stationType, const QString& serial) {
    if (stationType == QLatin1String("SBS10"))
        return serial;
    if (stationType == QLatin1String("XC04-WX") || stationType == QLatin1String("SC07-WX"))
        return stationType + u'-' + serial;
    return stationType + serial;
}

} // namespace

XSenseIntegration::XSenseIntegration(QString stateFile, QString apiBase, QString cognitoBase,
                                     QString shadowBase, QObject* parent)
    : Integration(parent), m_stateFile(std::move(stateFile)), m_apiBase(std::move(apiBase)),
      m_cognitoBase(std::move(cognitoBase)), m_shadowBase(std::move(shadowBase)) {
    const QJsonObject s = readJsonFile(m_stateFile);
    m_email = s.value("email").toString();
    m_refresh = s.value("refresh_token").toString();
    m_userId = s.value("user_id").toString();
    if (!m_refresh.isEmpty())
        m_app = s.value("app").toString(QStringLiteral("1220"));
}

HttpReply XSenseIntegration::send(const QByteArray& method, const QNetworkRequest& request,
                                  const QByteArray& body) {
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    return httpCall(*m_nam, method, request, body);
}

// Appel a l'API de l'application. La signature "mac" est le MD5 des valeurs,
// dans l'ordre d'ecriture, suivies du secret.
QJsonValue XSenseIntegration::call(const QString& code, const Params& params, QString* error) {
    const bool anonymous = code == QLatin1String("101001");
    if (!anonymous && !session(error))
        return {};
    const bool recent = m_app == QLatin1String("1400");
    QJsonObject body{{"clientType", recent ? "2" : "1"},
                     {"appVersion", recent ? "v1.40.0_20260612" : "v1.22.0_20240914.1"},
                     {"bizCode", code}, {"appCode", m_app}};
    QByteArray signedText;
    for (const auto& p : params) {
        body[p.first] = p.second;
        signedText += p.second.toUtf8();
    }
    body["mac"] = anonymous ? QStringLiteral("abcdefg")
                            : QString::fromLatin1(QCryptographicHash::hash(
                                  signedText + m_clientSecret, QCryptographicHash::Md5).toHex());
    QNetworkRequest req{QUrl(m_apiBase + "/app")};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!anonymous)
        req.setRawHeader("Authorization", m_access.toLatin1());
    const HttpReply r = send("POST", req, compact(body));
    const QJsonObject o = QJsonDocument::fromJson(r.body).object();
    if (o.value("reCode").toInt() != 200) {
        const QString errCode = text(o.value("errCode"));
        if (errCode == QLatin1String("10000008") || errCode == QLatin1String("10000020"))
            m_access.clear();   // session expiree : renouvelee au prochain appel
        *error = o.contains("reMsg") ? QStringLiteral("X-Sense : ") + o.value("reMsg").toString()
                                     : r.error.isEmpty() ? QStringLiteral("reponse X-Sense inattendue")
                                                         : r.error;
        return {};
    }
    return o.value("reData");
}

QJsonObject XSenseIntegration::cognito(const QByteArray& target, const QJsonObject& body,
                                       QString* error) {
    const QString base = m_cognitoBase.isEmpty()
                             ? QStringLiteral("https://cognito-idp.%1.amazonaws.com").arg(m_region)
                             : m_cognitoBase;
    QNetworkRequest req{QUrl(base + "/")};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-amz-json-1.1");
    req.setRawHeader("X-Amz-Target", "AWSCognitoIdentityProviderService." + target);
    const HttpReply r = send("POST", req, compact(body));
    const QJsonObject o = QJsonDocument::fromJson(r.body).object();
    if (r.status != 200)
        *error = o.contains("message") ? QStringLiteral("X-Sense : ") + o.value("message").toString()
                                       : r.error;
    return o;
}

bool XSenseIntegration::clientInfo(QString* error) {
    if (!m_clientId.isEmpty())
        return true;
    const QJsonObject o = call(QStringLiteral("101001"), {}, error).toObject();
    const QByteArray secret = QByteArray::fromBase64(o.value("clientSecret").toString().toLatin1());
    if (secret.size() < 6) {
        if (error->isEmpty())
            *error = QStringLiteral("reponse X-Sense inattendue");
        return false;
    }
    m_clientSecret = secret.mid(4, secret.size() - 5);
    m_clientId = o.value("clientId").toString();
    m_region = o.value("cgtRegion").toString();
    m_pool = o.value("userPoolId").toString();
    return true;
}

bool XSenseIntegration::session(QString* error) {
    if (m_refresh.isEmpty()) {
        *error = QStringLiteral("compte X-Sense non relie");
        return false;
    }
    if (!clientInfo(error))
        return false;
    if (!m_access.isEmpty() && epoch() < m_accessUntil)
        return true;
    const QJsonObject o = cognito("InitiateAuth",
        {{"AuthFlow", "REFRESH_TOKEN_AUTH"}, {"ClientId", m_clientId},
         {"AuthParameters", QJsonObject{{"REFRESH_TOKEN", m_refresh},
                                        {"SECRET_HASH", QString::fromLatin1(m_clientSecret)}}}},
        error).value("AuthenticationResult").toObject();
    m_access = o.value("AccessToken").toString();
    if (m_access.isEmpty()) {
        *error = QStringLiteral("session X-Sense refusee : relier a nouveau le compte");
        return false;
    }
    m_accessUntil = epoch() + o.value("ExpiresIn").toInt(3600) - 60;
    return true;
}

// setup({"email","password"}) : connexion SRP, le mot de passe ne part jamais.
Result XSenseIntegration::setup(const QJsonObject& request) {
    const QString email = request.value("email").toString().trimmed();
    const QString password = request.value("password").toString();
    if (email.isEmpty() || password.isEmpty())
        return Result::fail(QStringLiteral("adresse et mot de passe du compte X-Sense requis"));
    QString error;
    // Un echec laisse la session en place telle quelle.
    const QString previous = m_app;
    m_app = QStringLiteral("1400");
    m_clientId.clear();
    m_access.clear();
    auto failed = [this, previous](const QString& why) {
        m_app = previous;
        m_clientId.clear();
        return Result::fail(why);
    };
    if (!clientInfo(&error))
        return failed(error);

    auto secretHash = [this](const QString& who) {
        return QString::fromLatin1(
            xsense::hmacSha256(m_clientSecret, (who + m_clientId).toUtf8()).toBase64());
    };
    QByteArray random(128, '\0');
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(random.data()), 32);
    const xsense::Srp srp(random);

    const QJsonObject challenge = cognito("InitiateAuth",
        {{"AuthFlow", "USER_SRP_AUTH"}, {"ClientId", m_clientId},
         {"AuthParameters", QJsonObject{{"USERNAME", email},
                                        {"SRP_A", QString::fromLatin1(srp.publicA())},
                                        {"SECRET_HASH", secretHash(email)}}}},
        &error).value("ChallengeParameters").toObject();
    if (challenge.isEmpty())
        return failed(error.isEmpty() ? QStringLiteral("reponse X-Sense inattendue") : error);

    const QString userId = challenge.value("USERNAME").toString();
    const QByteArray block = challenge.value("SECRET_BLOCK").toString().toLatin1();
    const QByteArray stamp = xsense::cognitoTimestamp(QDateTime::currentDateTimeUtc());
    const QByteArray signature = srp.signature(
        m_pool.section(u'_', 1), challenge.value("USER_ID_FOR_SRP").toString(), password,
        challenge.value("SALT").toString().toLatin1(),
        challenge.value("SRP_B").toString().toLatin1(), QByteArray::fromBase64(block), stamp);

    const QJsonObject tokens = cognito("RespondToAuthChallenge",
        {{"ChallengeName", "PASSWORD_VERIFIER"}, {"ClientId", m_clientId},
         {"ChallengeResponses",
          QJsonObject{{"TIMESTAMP", QString::fromLatin1(stamp)}, {"USERNAME", userId},
                      {"PASSWORD_CLAIM_SECRET_BLOCK", QString::fromLatin1(block)},
                      {"PASSWORD_CLAIM_SIGNATURE", QString::fromLatin1(signature)},
                      {"SECRET_HASH", secretHash(userId)}}}},
        &error).value("AuthenticationResult").toObject();
    if (tokens.value("RefreshToken").toString().isEmpty())
        return failed(error.isEmpty() ? QStringLiteral("connexion X-Sense refusee") : error);

    m_email = email;
    m_userId = userId;
    m_refresh = tokens.value("RefreshToken").toString();
    m_access = tokens.value("AccessToken").toString();
    m_accessUntil = epoch() + tokens.value("ExpiresIn").toInt(3600) - 60;
    m_keysUntil = 0;
    m_cameraTokens.clear();
    if (!writeSecretFile(m_stateFile, {{"email", m_email}, {"user_id", m_userId},
                                       {"refresh_token", m_refresh}, {"app", m_app}}))
        return Result::fail(QStringLiteral("session non enregistree : dossier d'etat en lecture seule ?"));
    return {true, {}, {{"linked", true}}};
}

Result XSenseIntegration::status() const {
    return {true, {}, {{"configured", !m_refresh.isEmpty()},
                       {"relink", !m_refresh.isEmpty() && m_app != QLatin1String("1400")}}};
}

// Cles temporaires pour lire les "shadows" ; renouvelees toutes les 10 minutes.
bool XSenseIntegration::awsKeys(QString* error) {
    if (epoch() < m_keysUntil)
        return true;
    const QJsonObject o = call(QStringLiteral("101003"), {{"userName", m_email}}, error).toObject();
    m_keyId = o.value("accessKeyId").toString().toLatin1();
    m_secretKey = o.value("secretAccessKey").toString().toLatin1();
    m_sessionToken = o.value("sessionToken").toString().toLatin1();
    if (m_keyId.isEmpty())
        return false;
    m_keysUntil = epoch() + 600;
    return true;
}

QJsonObject XSenseIntegration::shadow(const QString& region, const QString& thing,
                                      const QString& page, bool* missing, QString* error) {
    *missing = false;
    if (!awsKeys(error))
        return {};
    const QString base = m_shadowBase.isEmpty()
                             ? QStringLiteral("https://%1.x-sense-iot.com").arg(region)
                             : m_shadowBase;
    const QByteArray path = "/things/" + QUrl::toPercentEncoding(thing) + "/shadow";
    const QByteArray query = "name=" + QUrl::toPercentEncoding(page);
    const QUrl url = QUrl::fromEncoded(base.toLatin1() + path + '?' + query);
    const QByteArray host = url.authority().toLatin1();
    const QByteArray date =
        QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")).toLatin1();
    const QList<QPair<QByteArray, QByteArray>> headers{
        {"content-type", "application/x-amz-json-1.0"}, {"host", host},
        {"user-agent", "morfIoT"}, {"x-amz-date", date}, {"x-amz-security-token", m_sessionToken}};
    QNetworkRequest req(url);
    for (const auto& h : headers)
        if (h.first != "host")
            req.setRawHeader(h.first, h.second);
    req.setRawHeader("Authorization", xsense::sigV4Get(path, query, headers, m_keyId, m_secretKey,
                                                       region.toLatin1(), date));
    const HttpReply r = send("GET", req);
    if (r.status == 404) {
        *missing = true;
        return {};
    }
    if (r.status != 200) {
        m_keysUntil = 0;
        *error = r.error;
        return {};
    }
    return QJsonDocument::fromJson(r.body).object().value("state").toObject()
        .value("reported").toObject();
}

QVector<Found> XSenseIntegration::discover(QString* error) {
    QVector<Found> out;
    const QJsonArray houses =
        call(QStringLiteral("102007"), {{"utctimestamp", "0"}}, error).toArray();
    QStringList nodes;   // regions du service video
    for (const QJsonValue h : houses) {
        const QJsonObject house = h.toObject();
        const QString region = house.value("mqttRegion").toString();
        QString node = region.left(2).toUpper();
        if (node != QLatin1String("EU") && node != QLatin1String("CN"))
            node = QStringLiteral("US");
        if (!nodes.contains(node))
            nodes << node;
        const QJsonArray stations = call(QStringLiteral("103007"),
            {{"houseId", house.value("houseId").toString()}, {"utctimestamp", "0"}}, error)
            .toObject().value("stations").toArray();
        for (const QJsonValue s : stations) {
            const QJsonObject station = s.toObject();
            const QString stationSn = station.value("stationSn").toString();
            const QString stationType = station.value("category").toString();
            auto add = [&](const QString& sn, const QString& name, const QString& type) {
                out.push_back({sn, name.isEmpty() ? type + u' ' + sn.right(4) : name,
                               QStringLiteral("sensor"), {QStringLiteral("sensor")},
                               {{"region", region}, {"station_sn", stationSn},
                                {"station_type", stationType}, {"device_type", type}}});
            };
            const QJsonArray devices = station.value("devices").toArray();
            for (const QJsonValue d : devices) {
                const QJsonObject o = d.toObject();
                add(o.value("deviceSn").toString(), o.value("deviceName").toString(),
                    o.value("deviceType").toString());
            }
            // Un capteur Wi-Fi est sa propre station ; une base seule n'est pas un capteur.
            if (devices.isEmpty() && !stationType.startsWith(QLatin1String("SBS")))
                add(stationSn, station.value("stationName").toString(), stationType);
        }
    }
    findCameras(nodes, &out);
    return out;
}

// Un appel par station, quel que soit le nombre de capteurs rattaches.
QHash<QString, Reading> XSenseIntegration::read(const QVector<Device>& devices) {
    QHash<QString, Reading> out;
    QHash<QString, QJsonObject> pages;
    QHash<QString, QString> errors;
    QVector<Device> cameras;
    for (const Device& d : devices) {
        if (d.params.value("camera").toBool()) {
            cameras.push_back(d);
            continue;
        }
        const QString region = d.params.value("region").toString();
        const QString stationSn = d.params.value("station_sn").toString();
        const QString stationType = d.params.value("station_type").toString();
        const bool standalone = d.nativeId == stationSn;
        const QString key = thingName(stationType, stationSn) + (standalone ? "/i" : "/m");
        if (!pages.contains(key)) {
            const QString thing = thingName(stationType, stationSn);
            const QString first = standalone ? "2nd_info_" + stationSn : QStringLiteral("2nd_mainpage");
            const QString second = standalone ? "info_" + stationSn : QStringLiteral("mainpage");
            bool missing = false;
            QString error;
            QJsonObject page = shadow(region, thing, first, &missing, &error);
            if (missing)
                page = shadow(region, thing, second, &missing, &error);
            pages.insert(key, page);
            errors.insert(key, error);
        }
        const QJsonObject values = standalone
            ? pages.value(key)
            : pages.value(key).value("devs").toObject().value(d.nativeId).toObject();
        Reading r;
        if (values.isEmpty())
            r.error = errors.value(key).isEmpty() ? QStringLiteral("aucune donnee pour ce capteur")
                                                  : errors.value(key);
        else
            r = translate(values, d.params.value("device_type").toString());
        out.insert(d.id, r);
    }
    if (!cameras.isEmpty())
        readCameras(cameras, &out);
    return out;
}

} // namespace morfiot
