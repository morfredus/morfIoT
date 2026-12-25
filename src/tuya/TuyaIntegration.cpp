/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "tuya/TuyaIntegration.h"
#include "tuya/TuyaClient.h"
#include "tuya/TuyaListener.h"
#include "morfiot/SecretFile.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QThread>

namespace morfiot {

namespace {

// Datapoints des luminaires Tuya "v2" : 20 marche/arret, 21 mode, 22 luminosite
// (10..1000), 23 temperature (0..1000), 24 couleur (HHHHSSSSVVVV). Les prises et
// interrupteurs n'ont que le datapoint 1.
const QString kPower = QStringLiteral("20"), kMode = QStringLiteral("21"),
              kBright = QStringLiteral("22"), kTemp = QStringLiteral("23"),
              kColour = QStringLiteral("24"), kPlug = QStringLiteral("1");

struct Kelvin {
    int min, max;
    explicit Kelvin(const QJsonObject& params)
        : min(params.value("kelvin_min").toInt(2700)), max(params.value("kelvin_max").toInt(6500)) {
        if (max <= min) { min = 2700; max = 6500; }
    }
};

QString hsvHex(int h, int s, int v) {
    return QStringLiteral("%1%2%3")
        .arg(qBound(0, h, 360), 4, 16, QLatin1Char('0'))
        .arg(qBound(0, s, 1000), 4, 16, QLatin1Char('0'))
        .arg(qBound(0, v, 1000), 4, 16, QLatin1Char('0'));
}

// Tuya n'a pas de liste de scenes interrogeable en local : le catalogue est ici.
// Ambiances blanches (K, %), ambiances couleur (teinte, %, %) et animations de bande
// adressable, rejouees telles qu'enregistrees par l'application Tuya (datapoint 56).
struct White { const char* id; const char* name; int kelvin, percent; };
constexpr White kWhites[] = {{"lecture", "Lecture", 4000, 80},  {"detente", "Détente", 2700, 45},
                             {"travail", "Travail", 5500, 100}, {"veilleuse", "Veilleuse", 2700, 5}};
struct Tint { const char* id; const char* name; int hue, sat, value; };
constexpr Tint kTints[] = {{"coucher", "Coucher de soleil", 20, 90, 50},
                           {"ocean", "Océan", 195, 90, 60}, {"foret", "Forêt", 120, 80, 45}};
struct Animation { const char* id; const char* name; const char* data; };
constexpr Animation kAnimations[] = {
    {"islandais", "Bleu islandais", "ARkKVFRgAABkALEsAAAAAGQAwGQAAAAA"},
    {"lagon", "Vert lagon", "ARYKZGRgAABkAJJfAAAAAGQAxmAAAAAA"},
    {"multicolore", "Multicolore", "ARcDXl5gAABkADgvAAAAAGQAHlwAAAAAZADVRQAAAABkARpkAAAAAA=="},
    {"couleurs", "Couleurs mêlées", "ARgCZGTgAABkALI5AAAAAGQBCmQAAAAAZAEtZAAAAABkAT9kAAAAAA=="}};

// La longueur ou le nombre de pixels n'existent que sur les bandes adressables ; le
// datapoint 56 lui-meme (binaire) n'est pas rendu par la lecture locale.
bool isAddressable(const QJsonObject& dps) {
    return dps.contains(QStringLiteral("53")) || dps.contains(QStringLiteral("47"));
}

QJsonArray tuyaScenes(const QJsonObject& dps) {
    QJsonArray out;
    auto add = [&out](const char* id, const char* name) {
        out.append(QJsonObject{{"id", QString::fromUtf8(id)}, {"name", QString::fromUtf8(name)}});
    };
    if (dps.contains(kTemp))
        for (const White& w : kWhites) add(w.id, w.name);
    if (dps.contains(kColour))
        for (const Tint& t : kTints) add(t.id, t.name);
    if (isAddressable(dps) && dps.contains(kColour))   // animations en couleur : pas sur une bande blanche
        for (const Animation& a : kAnimations) add(a.id, a.name);
    return out;
}

QJsonObject sceneDps(const QString& id, const Kelvin& k) {
    for (const White& w : kWhites)
        if (id == QLatin1String(w.id))
            return {{kPower, true}, {kMode, "white"}, {kBright, qMax(10, w.percent * 10)},
                    {kTemp, qBound(0, qRound((w.kelvin - k.min) * 1000.0 / (k.max - k.min)), 1000)}};
    for (const Tint& t : kTints)
        if (id == QLatin1String(t.id))
            return {{kPower, true}, {kMode, "colour"},
                    {kColour, hsvHex(t.hue, t.sat * 10, t.value * 10)}};
    for (const Animation& a : kAnimations)
        if (id == QLatin1String(a.id))
            return {{kPower, true}, {kMode, "scene"},
                    {QStringLiteral("56"), QString::fromLatin1(a.data)}};
    return {};
}

Reading translate(const QJsonObject& dps, const QJsonObject& params) {
    Reading r;
    r.ok = true;
    if (!dps.contains(kPower)) {
        r.type = QStringLiteral("switch");
        r.capabilities = {QStringLiteral("switch")};
        r.state["on"] = dps.value(kPlug).toBool();
        return r;
    }
    const Kelvin k(params);
    r.type = QStringLiteral("light");
    r.capabilities = {QStringLiteral("switch")};
    r.state["on"] = dps.value(kPower).toBool();
    const bool colour = dps.value(kMode).toString() == QLatin1String("colour");
    r.state["mode"] = colour ? "color" : "white";
    if (dps.contains(kBright)) {
        r.capabilities << QStringLiteral("brightness");
        r.state["brightness"] = qRound(dps.value(kBright).toInt() / 10.0);
    }
    if (dps.contains(kTemp)) {
        r.capabilities << QStringLiteral("color_temperature");
        r.state["color_temperature"] =
            k.min + qRound(dps.value(kTemp).toInt() * (k.max - k.min) / 1000.0);
    }
    const QString hex = dps.value(kColour).toString();
    if (dps.contains(kColour)) {
        r.capabilities << QStringLiteral("color");
        if (hex.size() >= 12) {
            r.state["color"] = QJsonObject{{"h", hex.mid(0, 4).toInt(nullptr, 16)},
                                           {"s", qRound(hex.mid(4, 4).toInt(nullptr, 16) / 10.0)}};
            if (colour)   // en mode couleur, l'intensite est le V de la couleur
                r.state["brightness"] = qRound(hex.mid(8, 4).toInt(nullptr, 16) / 10.0);
        }
    }
    const QJsonArray scenes = tuyaScenes(dps);
    if (!scenes.isEmpty()) {
        r.capabilities << QStringLiteral("scene");
        r.state["scenes"] = scenes;
    }
    return r;
}

// Une lampe en Wi-Fi peut manquer une demande de connexion, et n'accepte qu'une
// session a la fois : reessayer avant d'annoncer un echec.
bool openSession(TuyaClient& client) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (attempt)
            QThread::msleep(300);
        if (client.connectAndNegotiate(2000))
            return true;
        if (QThread::currentThread()->isInterruptionRequested())
            break;
    }
    return false;
}

} // namespace

TuyaIntegration::TuyaIntegration(QString stateFile, bool listen, QObject* parent)
    : Integration(parent), m_stateFile(std::move(stateFile)), m_listen(listen),
      m_keys(readJsonFile(m_stateFile).value("keys").toObject()) {}

void TuyaIntegration::start() {
    if (!m_listen)
        return;
    m_listener = new TuyaListener(this);
    if (!m_listener->start())
        qWarning("morfIoT/tuya : ports UDP 6666/6667 indisponibles, decouverte coupee");
}

// Formes acceptees :
//   {"devices": [{"id","key",...}]}   contenu du devices.json de tinytuya
//   {"ini": "keys\\<id>=<key>..."}    section [tuya] du settings.ini de LanAtlas
Result TuyaIntegration::setup(const QJsonObject& request) {
    QHash<QString, QString> found;
    for (const QJsonValue v : request.value("devices").toArray()) {
        const QJsonObject o = v.toObject();
        found.insert(o.value("id").toString(), o.value("key").toString());
    }
    static const QRegularExpression line(
        QStringLiteral("^keys[\\\\/]([A-Za-z0-9]+)=\"?(.+?)\"?\\s*$"),
        QRegularExpression::MultilineOption);
    auto it = line.globalMatch(request.value("ini").toString());
    while (it.hasNext()) {
        const auto m = it.next();
        found.insert(m.captured(1), m.captured(2));
    }

    int imported = 0;
    {
        QMutexLocker lock(&m_mutex);
        for (auto k = found.constBegin(); k != found.constEnd(); ++k) {
            if (k.key().isEmpty() || k.value().toLatin1().size() != 16)
                continue;
            m_keys.insert(k.key(), k.value());
            ++imported;
        }
    }
    if (imported == 0)
        return Result::fail(QStringLiteral("aucune local key de 16 caracteres trouvee"));
    if (!writeSecretFile(m_stateFile, {{"keys", m_keys}}))
        return Result::fail(QStringLiteral("cles non enregistrees : dossier d'etat en lecture seule ?"));
    return {true, {}, {{"imported", imported}}};
}

Result TuyaIntegration::status() const {
    QMutexLocker lock(&m_mutex);
    return {true, {}, {{"configured", !m_keys.isEmpty()}, {"keys", m_keys.size()}}};
}

QVector<Found> TuyaIntegration::discover(QString* error) {
    QVector<Found> out;
    if (!m_listener) {
        *error = QStringLiteral("ecoute UDP inactive");
        return out;
    }
    for (const TuyaAnnounce& a : m_listener->announces()) {
        Found f;
        f.nativeId = a.deviceId;
        f.name = QStringLiteral("Tuya ") + a.deviceId.right(6);
        f.type = QStringLiteral("light");
        f.capabilities = {QStringLiteral("switch")};
        f.params = {{"ip", a.ip}, {"version", a.version}};
        out.push_back(f);
    }
    return out;
}

QByteArray TuyaIntegration::keyFor(const Device& d) const {
    const QString own = d.params.value("local_key").toString();
    if (!own.isEmpty())
        return own.toLatin1();
    QMutexLocker lock(&m_mutex);
    return m_keys.value(d.nativeId).toString().toLatin1();
}

Result TuyaIntegration::accept(const Device& d) const {
    if (keyFor(d).size() != 16)
        return Result::fail(QStringLiteral("missing_local_key"));
    return {};
}

// L'adresse entendue en broadcast prime sur l'adresse enregistree : elle suit les
// changements de bail DHCP.
bool TuyaIntegration::resolve(const Device& d, QString* host, QString* error) const {
    *host = d.params.value("ip").toString();
    QString version = d.params.value("version").toString();
    if (m_listener) {
        for (const TuyaAnnounce& a : m_listener->announces()) {
            if (a.deviceId == d.nativeId) {
                *host = a.ip;
                version = a.version;
            }
        }
    }
    if (host->isEmpty()) {
        *error = QStringLiteral("adresse inconnue : appareil pas encore entendu sur le reseau");
        return false;
    }
    if (!version.isEmpty() && version != QLatin1String("3.5")) {
        *error = QStringLiteral("protocole Tuya %1 pas encore gere (3.5 seulement)").arg(version);
        return false;
    }
    return true;
}

QHash<QString, Reading> TuyaIntegration::read(const QVector<Device>& devices) {
    QHash<QString, Reading> out;
    for (const Device& d : devices) {
        Reading r;
        QString host;
        if (resolve(d, &host, &r.error)) {
            TuyaClient client(host, d.nativeId.toLatin1(), keyFor(d),
                              quint16(d.params.value("port").toInt(6668)));
            bool ok = false;
            QJsonObject dps;
            if (openSession(client))
                dps = client.queryStatus(&ok);
            if (ok && !m_logged.contains(d.id)) {
                // Une fois par appareil : les numeros des reglages qu'il declare (sans les
                // valeurs), pour comprendre ce qu'un modele inconnu sait faire.
                m_logged.insert(d.id);
                qInfo("morfIoT/tuya : %s declare les datapoints %s", qUtf8Printable(d.ref),
                      qUtf8Printable(dps.keys().join(u' ')));
            }
            if (ok)
                r = translate(dps, d.params);
            else
                r.error = client.error();
        }
        out.insert(d.id, r);
    }
    return out;
}

Result TuyaIntegration::execute(const Device& d, const QString& capability,
                                const QJsonValue& value) {
    QString host, error;
    if (!resolve(d, &host, &error))
        return Result::fail(error);
    TuyaClient client(host, d.nativeId.toLatin1(), keyFor(d),
                      quint16(d.params.value("port").toInt(6668)));
    if (!openSession(client))
        return Result::fail(client.error());
    // L'etat actuel decide du datapoint a ecrire (lampe ou prise, blanc ou couleur).
    bool ok = false;
    const QJsonObject now = client.queryStatus(&ok);
    if (!ok)
        return Result::fail(client.error());

    const bool light = now.contains(kPower);
    QJsonObject dps;
    if (capability == QLatin1String("scene")) {
        dps = sceneDps(value.toString(), Kelvin(d.params));
    } else if (capability == QLatin1String("switch")) {
        dps[light ? kPower : kPlug] = value.toBool();
    } else if (capability == QLatin1String("brightness")) {
        const int raw = qBound(10, qRound(value.toDouble() * 10), 1000);
        const QString hex = now.value(kColour).toString();
        if (now.value(kMode).toString() == QLatin1String("colour") && hex.size() >= 12)
            dps[kColour] = hex.left(8) + hsvHex(0, 0, raw).right(4);
        else
            dps[kBright] = raw;
    } else if (capability == QLatin1String("color_temperature")) {
        const Kelvin k(d.params);
        dps[kMode] = "white";
        dps[kTemp] = qBound(0, qRound((value.toDouble() - k.min) * 1000.0 / (k.max - k.min)), 1000);
    } else {   // color
        const QJsonObject c = value.toObject();
        const QString hex = now.value(kColour).toString();
        const bool colour = now.value(kMode).toString() == QLatin1String("colour");
        const int v = (colour && hex.size() >= 12) ? hex.mid(8, 4).toInt(nullptr, 16)
                                                   : now.value(kBright).toInt(1000);
        dps[kMode] = "colour";
        dps[kColour] = hsvHex(qRound(c.value("h").toDouble()),
                              qRound(c.value("s").toDouble() * 10), v);
    }
    if (!client.setDps(dps))
        return Result::fail(client.error());
    return {};
}

} // namespace morfiot
