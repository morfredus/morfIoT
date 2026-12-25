/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "hue/HueIntegration.h"
#include "morfiot/SecretFile.h"

#include <QColor>
#include <QJsonArray>
#include <cmath>

namespace morfiot {

namespace {
// Effets propres aux lampes Hue, proposes a cote des scenes du pont.
QString effectName(const QString& effect) {
    static const QHash<QString, QString> names{
        {"no_effect", "Sans effet"}, {"candle", "Bougie"}, {"fire", "Feu de cheminée"},
        {"prism", "Prisme"}, {"sparkle", "Scintillement"}, {"opal", "Opale"},
        {"glisten", "Reflets"}, {"underwater", "Sous l'eau"}, {"cosmos", "Cosmos"},
        {"sunbeam", "Rayon de soleil"}, {"enchant", "Enchantement"}};
    return names.value(effect, effect);
}
double toLinear(double c) {
    return c > 0.04045 ? std::pow((c + 0.055) / 1.055, 2.4) : c / 12.92;
}
double toGamma(double c) {
    return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}
}

QPointF hueSatToXy(double hue, double sat) {
    const QColor rgb = QColor::fromHsvF(float(std::fmod(hue, 360.0) / 360.0),
                                        float(sat / 100.0), 1.0f);
    const double r = toLinear(rgb.redF()), g = toLinear(rgb.greenF()), b = toLinear(rgb.blueF());
    const double x = r * 0.4124 + g * 0.3576 + b * 0.1805;
    const double y = r * 0.2126 + g * 0.7152 + b * 0.0722;
    const double z = r * 0.0193 + g * 0.1192 + b * 0.9505;
    return {x / (x + y + z), y / (x + y + z)};
}

void xyToHueSat(const QPointF& xy, int* hue, int* sat) {
    const double y = 1.0, x = xy.y() > 0 ? xy.x() / xy.y() : 0,
                 z = xy.y() > 0 ? (1.0 - xy.x() - xy.y()) / xy.y() : 0;
    double r = x * 3.2406 - y * 1.5372 - z * 0.4986;
    double g = -x * 0.9689 + y * 1.8758 + z * 0.0415;
    double b = x * 0.0557 - y * 0.2040 + z * 1.0570;
    const double top = std::max({r, g, b, 1e-9});
    r = std::max(r, 0.0) / top;
    g = std::max(g, 0.0) / top;
    b = std::max(b, 0.0) / top;
    const QColor c = QColor::fromRgbF(float(toGamma(r)), float(toGamma(g)), float(toGamma(b)));
    *hue = std::max(0, c.hsvHue());
    *sat = qRound(c.hsvSaturationF() * 100);
}

HueIntegration::HueIntegration(QString stateFile, QObject* parent)
    : Integration(parent), m_stateFile(std::move(stateFile)) {
    const QJsonObject s = readJsonFile(m_stateFile);
    m_base = s.value("base").toString();
    m_key = s.value("key").toString().toLatin1();
    m_certificate = s.value("certificate").toString().toLatin1();
}

HttpReply HueIntegration::call(const QByteArray& method, const QString& path,
                               const QByteArray& body) {
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(m_base + path)};
    req.setRawHeader("hue-application-key", m_key);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    return httpCall(*m_nam, method, req, body, m_certificate);
}

// setup({"host": "<adresse du pont>"}), bouton du pont presse juste avant.
// "scheme": "http" ne sert qu'aux tests.
Result HueIntegration::setup(const QJsonObject& request) {
    const QString host = request.value("host").toString().trimmed();
    if (host.isEmpty() || host.contains(u'/') || host.contains(u'@'))
        return Result::fail(QStringLiteral("adresse du pont attendue (champ host)"));
    const QString scheme = request.value("scheme").toString() == "http" ? "http" : "https";
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    m_nam->clearConnectionCache();
    QNetworkRequest req{QUrl(scheme + "://" + host + "/api")};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    const HttpReply reply = httpCall(*m_nam, "POST", req,
                                     R"({"devicetype":"morfiot#hub"})", "*");
    const QJsonObject first = QJsonDocument::fromJson(reply.body).array().first().toObject();
    const QString key = first.value("success").toObject().value("username").toString();
    if (key.isEmpty()) {
        if (first.value("error").toObject().value("type").toInt() == 101)
            return Result::fail(QStringLiteral("presser le bouton du pont puis recommencer"));
        return Result::fail(reply.error.isEmpty() ? QStringLiteral("reponse inattendue du pont")
                                                  : reply.error);
    }
    m_base = scheme + "://" + host;
    m_key = key.toLatin1();
    m_certificate = reply.certificate;
    m_nam->clearConnectionCache();
    if (!writeSecretFile(m_stateFile, {{"base", m_base}, {"key", key},
                                       {"certificate", QString::fromLatin1(m_certificate)}}))
        return Result::fail(QStringLiteral("cle non enregistree : dossier d'etat en lecture seule ?"));
    return {true, {}, {{"paired", true}}};
}

Result HueIntegration::status() const {
    return {true, {}, {{"configured", !m_key.isEmpty()}, {"bridge", m_base}}};
}

bool HueIntegration::lights(QHash<QString, Reading>* out, QVector<Found>* found, QString* error) {
    if (m_key.isEmpty()) {
        *error = QStringLiteral("pont Hue non appaire");
        return false;
    }
    const HttpReply reply = call("GET", "/clip/v2/resource/light");
    const QJsonDocument doc = QJsonDocument::fromJson(reply.body);
    if (reply.status != 200 || !doc.object().contains("data")) {
        *error = reply.error.isEmpty() ? QStringLiteral("reponse inattendue du pont") : reply.error;
        return false;
    }
    // Scenes du pont, rangees par lampe concernee. Rappeler une scene agit sur toute sa
    // piece ou zone, comme dans l'application Hue. Sans reponse, les lampes restent pilotables.
    QHash<QString, QJsonArray> scenes;
    const QJsonArray all = QJsonDocument::fromJson(call("GET", "/clip/v2/resource/scene").body)
                               .object().value("data").toArray();
    // Une meme scene existe souvent dans la piece et dans une zone : le nom du groupe les
    // distingue, et seulement dans ce cas.
    QHash<QString, int> twins;
    for (const QJsonValue v : all)
        ++twins[v.toObject().value("metadata").toObject().value("name").toString()];
    QHash<QString, QString> groups;
    if (std::any_of(twins.cbegin(), twins.cend(), [](int n) { return n > 1; })) {
        for (const char* kind : {"room", "zone"}) {
            const QString path = QStringLiteral("/clip/v2/resource/") + QLatin1String(kind);
            for (const QJsonValue g : QJsonDocument::fromJson(call("GET", path).body)
                                          .object().value("data").toArray())
                groups.insert(g.toObject().value("id").toString(),
                              g.toObject().value("metadata").toObject().value("name").toString());
        }
    }
    for (const QJsonValue v : all) {
        const QJsonObject s = v.toObject();
        QString name = s.value("metadata").toObject().value("name").toString();
        const QString group = groups.value(s.value("group").toObject().value("rid").toString());
        if (twins.value(name) > 1 && !group.isEmpty())
            name += " (" + group + ")";
        const QJsonObject scene{{"id", s.value("id")}, {"name", name}};
        for (const QJsonValue a : s.value("actions").toArray())
            scenes[a.toObject().value("target").toObject().value("rid").toString()].append(scene);
    }
    for (const QJsonValue v : doc.object().value("data").toArray()) {
        const QJsonObject l = v.toObject();
        const QString id = l.value("id").toString();
        Reading r;
        r.ok = true;
        r.type = QStringLiteral("light");
        r.capabilities = {QStringLiteral("switch")};
        r.state["on"] = l.value("on").toObject().value("on").toBool();
        if (l.contains("dimming")) {
            r.capabilities << QStringLiteral("brightness");
            r.state["brightness"] = qRound(l.value("dimming").toObject().value("brightness").toDouble());
        }
        if (l.contains("color_temperature")) {
            r.capabilities << QStringLiteral("color_temperature");
            const int mirek = l.value("color_temperature").toObject().value("mirek").toInt();
            if (mirek > 0)
                r.state["color_temperature"] = qRound(1000000.0 / mirek);
        }
        if (l.contains("color")) {
            r.capabilities << QStringLiteral("color");
            const QJsonObject xy = l.value("color").toObject().value("xy").toObject();
            int h = 0, s = 0;
            xyToHueSat({xy.value("x").toDouble(), xy.value("y").toDouble()}, &h, &s);
            r.state["color"] = QJsonObject{{"h", h}, {"s", s}};
        }
        QJsonArray offered = scenes.value(id);
        for (const QJsonValue e : l.value("effects").toObject().value("effect_values").toArray())
            offered.append(QJsonObject{{"id", "fx:" + e.toString()}, {"name", effectName(e.toString())}});
        if (!offered.isEmpty()) {
            r.capabilities << QStringLiteral("scene");
            r.state["scenes"] = offered;
        }
        if (out)
            out->insert(id, r);
        if (found)
            found->push_back({id, l.value("metadata").toObject().value("name").toString(id),
                              r.type, r.capabilities, {}});
    }
    return true;
}

QVector<Found> HueIntegration::discover(QString* error) {
    QVector<Found> found;
    lights(nullptr, &found, error);
    return found;
}

QHash<QString, Reading> HueIntegration::read(const QVector<Device>& devices) {
    QHash<QString, Reading> all, out;
    QString error;
    const bool ok = lights(&all, nullptr, &error);
    for (const Device& d : devices) {
        Reading r = all.value(d.nativeId);
        if (!r.ok)
            r.error = ok ? QStringLiteral("lampe inconnue du pont") : error;
        out.insert(d.id, r);
    }
    return out;
}

Result HueIntegration::execute(const Device& d, const QString& capability,
                               const QJsonValue& value) {
    QJsonObject body;
    const QString scene = value.toString();
    if (capability == QLatin1String("scene") && scene.startsWith(QLatin1String("fx:"))) {
        body["effects"] = QJsonObject{{"effect", scene.mid(3)}};
    } else if (capability == QLatin1String("scene")) {
        body["recall"] = QJsonObject{{"action", "active"}};
    } else if (capability == QLatin1String("switch")) {
        body["on"] = QJsonObject{{"on", value.toBool()}};
    } else if (capability == QLatin1String("brightness")) {
        body["dimming"] = QJsonObject{{"brightness", value.toDouble()}};
    } else if (capability == QLatin1String("color_temperature")) {
        body["color_temperature"] =
            QJsonObject{{"mirek", qBound(153, qRound(1000000.0 / value.toDouble()), 500)}};
    } else {
        const QPointF xy = hueSatToXy(value.toObject().value("h").toDouble(),
                                      value.toObject().value("s").toDouble());
        body["color"] = QJsonObject{{"xy", QJsonObject{{"x", xy.x()}, {"y", xy.y()}}}};
    }
    const QString target = body.contains("recall") ? "scene/" + scene : "light/" + d.nativeId;
    const HttpReply reply = call("PUT", "/clip/v2/resource/" + target,
                                 QJsonDocument(body).toJson(QJsonDocument::Compact));
    const QJsonArray errors = QJsonDocument::fromJson(reply.body).object().value("errors").toArray();
    if (!errors.isEmpty())
        return Result::fail(errors.first().toObject().value("description").toString());
    if (reply.status != 200)
        return Result::fail(reply.error);
    return {};
}

} // namespace morfiot
