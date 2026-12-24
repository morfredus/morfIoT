/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "xsense/XSenseLocal.h"
#include "xsense/MqttBroker.h"
#include "morfiot/SecretFile.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QThread>

namespace morfiot {

namespace {
constexpr int kSilence = 35 * 60;       // la base repete tout toutes les 15 minutes
constexpr int kCloudPeriod = 60;
constexpr int kCloudValidity = 5 * 60;  // au-dela, une valeur du cloud est perimee
constexpr int kMaxNodes = 200;

qint64 epoch() { return QDateTime::currentSecsSinceEpoch(); }
const QString kStation = QStringLiteral("SBS50");
} // namespace

XSenseLocal::XSenseLocal(XSenseIntegration* cloud, bool cloudLinked, QString stateDir,
                         quint16 mqttPort)
    : m_cloud(cloud), m_thread(new QThread(this)), m_stateDir(std::move(stateDir)),
      m_port(mqttPort), m_linked(cloudLinked) {
    m_relink = m_cloud->status().data.value("relink").toBool();
    m_cloud->setParent(nullptr);
    m_cloud->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_cloud, &QObject::deleteLater);
    m_thread->start();
}

XSenseLocal::~XSenseLocal() {
    m_thread->quit();
    m_thread->wait();
}

// Serveur MQTT cree dans le fil de l'integration. Le mot de passe est tire une
// fois puis conserve : il est saisi a la main dans l'application X-Sense.
void XSenseLocal::start() {
    const QString file = m_stateDir + "/xsense-mqtt.json";
    m_password = readJsonFile(file).value("password").toString();
    if (m_password.isEmpty()) {
        QByteArray random(8, '\0');
        QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(random.data()), 2);
        m_password = QString::fromLatin1(random.toHex());
        writeSecretFile(file, {{"password", m_password}});
    }
    m_broker = new MqttBroker("xsense", m_password.toLatin1(), this);
    connect(m_broker, &MqttBroker::message, this, &XSenseLocal::receive);
    if (!m_broker->listen(QHostAddress::AnyIPv4, m_port)) {
        m_brokerError = QStringLiteral("port %1 indisponible").arg(m_port);
        qWarning("morfIoT: serveur MQTT X-Sense : %s", qPrintable(m_brokerError));
    }
}

quint16 XSenseLocal::mqttPort() const { return m_broker ? m_broker->port() : 0; }

// Sujets utiles :
//   homeassistant/<composant>/<noeud>/<noeud>_<entite>/config | state
//   xsense/sbs50/<noeud>/state            message groupe (thermometres, eau)
//   xsense/sbs50/SBS50<serie>/availability
// La config d'une entite dit ou lire sa valeur (state_topic) et sous quelle cle.
void XSenseLocal::receive(const QString& topic, const QByteArray& payload) {
    if (m_seenTopics.contains(topic) || m_seenTopics.size() < 500) {
        const bool isNew = !m_seenTopics.contains(topic);
        m_seenTopics[topic] = QString::fromUtf8(payload.left(2000));
        // Fichier de diagnostic : ce que CETTE base publie vraiment.
        if (isNew)
            writeSecretFile(m_stateDir + "/xsense-mqtt-seen.json", m_seenTopics);
    }
    const QStringList parts = topic.split(u'/');
    auto isNode = [](const QString& s) { return s.startsWith(kStation) && s.contains(u'_'); };
    auto node = [this](const QString& id) -> Node* {
        if (!m_nodes.contains(id) && m_nodes.size() >= kMaxNodes)
            return nullptr;
        Node& n = m_nodes[id];
        n.seen = epoch();
        return &n;
    };

    if (parts.size() == 4 && parts[0] == "xsense") {
        if (parts[3] == "availability") {
            m_stations[parts[2]] = QString::fromUtf8(payload).trimmed();
        } else if (parts[3] == "state" && isNode(parts[2])) {
            if (Node* n = node(parts[2])) {
                n->payloads[topic] = payload;
                n->online = QJsonDocument::fromJson(payload).object().value("online").toBool(true);
            }
        }
        return;
    }
    if (parts.size() != 5 || parts[0] != "homeassistant" || !isNode(parts[2])
        || !parts[3].startsWith(parts[2] + u'_'))
        return;
    Node* n = node(parts[2]);
    if (!n)
        return;
    const QString id = parts[3].mid(parts[2].size() + 1);
    if (parts[4] == "state") {
        n->payloads[topic] = payload;
        Entity& entity = n->entities[id];
        if (entity.topic.isEmpty())
            entity.topic = topic;
    } else if (parts[4] == "config") {
        const QJsonObject c = QJsonDocument::fromJson(payload).object();
        Entity& entity = n->entities[id];
        entity.deviceClass = c.value("device_class").toString();
        entity.on = c.value("payload_on").toString();
        entity.topic = c.value("state_topic").toString();
        // Deux formes de gabarit : {{ value_json.x }} et
        // {{ 'ON' if value_json.x else 'OFF' }}.
        static const QRegularExpression field(QStringLiteral("value_json\\.(\\w+)"));
        const QString form = c.value("value_template").toString();
        entity.field = field.match(form).captured(1);
        entity.ternary = form.contains(QLatin1String(" if "));
        const QString model = c.value("device").toObject().value("model").toString();
        if (!model.isEmpty())
            n->model = model;
    }
}

Reading XSenseLocal::local(const Device& d) const {
    Reading r;
    const QString station = kStation + d.params.value("station_sn").toString();
    const auto node = m_nodes.constFind(station + u'_' + d.nativeId);
    if (node == m_nodes.constEnd() || epoch() - node->seen > kSilence) {
        r.error = QStringLiteral("aucun message recent de la base");
        return r;
    }
    if (m_stations.value(station) == "offline") {
        r.error = QStringLiteral("base hors ligne");
        return r;
    }
    // Base partie (Pi qui change d'adresse, coupure) : ses dernieres valeurs ne
    // doivent pas masquer le cloud en attendant le delai de silence.
    if (m_broker && m_broker->clients() == 0) {
        r.error = QStringLiteral("base deconnectee");
        return r;
    }
    if (!node->online) {
        r.error = QStringLiteral("capteur hors ligne");
        return r;
    }
    for (auto it = node->entities.constBegin(); it != node->entities.constEnd(); ++it) {
        const Entity& e = it.value();
        const QByteArray payload = node->payloads.value(e.topic);
        if (payload.isEmpty())
            continue;
        const QJsonObject json = QJsonDocument::fromJson(payload).object();
        const QJsonValue v = json.value(e.field.isEmpty() ? QStringLiteral("status") : e.field);
        if (v.isUndefined() && !e.field.isEmpty())
            continue;
        const QString value = e.ternary ? (v.toBool() ? QStringLiteral("ON") : QStringLiteral("OFF"))
                              : v.isString() ? v.toString()
                              : v.isDouble() ? QString::number(v.toDouble())
                              : QString::fromUtf8(payload).trimmed();
        auto is = [&](const char* fallback) {
            return value.compare(e.on.isEmpty() ? QString::fromLatin1(fallback) : e.on,
                                 Qt::CaseInsensitive) == 0;
        };
        bool number = false;
        const double n = value.toDouble(&number);
        // Par identifiant, pas par classe : les seuils de reglage (temp_min,
        // humidity_max, temp_alarm) partagent les classes des mesures.
        const QString& id = it.key();
        if (id == "online") {
            if (value.compare(QLatin1String("Offline"), Qt::CaseInsensitive) == 0) {
                r.error = QStringLiteral("capteur hors ligne");
                return r;
            }
        } else if (id == "smokealarm" || id == "coalarm" || id == "heatalarm"
                   || e.deviceClass == "moisture") {
            r.state["alarm"] = is("Detected") || r.state.value("alarm").toBool();
        } else if (id.endsWith("fault")) {
            r.state["fault"] = is("Fault") || r.state.value("fault").toBool();
        } else if (id == "lifeend") {
            r.state["end_of_life"] = is("EOL");
        } else if (id == "muted") {
            r.state["muted"] = is("Muted");
        } else if ((id == "temperature" || id == "humidity") && number) {
            r.state[id] = n;
        } else if (id == "battery" || id == "battery_low") {
            if (number)
                r.state["battery_percent"] = n;
            else
                r.state["battery_low"] = is("Low");
        } else if (id == "co_ppm" && number) {
            r.state["co_ppm"] = n;
        }
    }
    r.ok = !r.state.isEmpty();
    if (!r.ok)
        r.error = QStringLiteral("aucune mesure publiee par la base");
    return r;
}

// Lance une lecture du cloud sans l'attendre. Une seule a la fois.
void XSenseLocal::refreshCloud(const QVector<Device>& devices) {
    QMutexLocker lock(&m_mutex);
    if (!m_linked || m_cloudBusy || epoch() - m_cloudAsked < kCloudPeriod)
        return;
    m_cloudBusy = true;
    m_cloudAsked = epoch();
    QMetaObject::invokeMethod(m_cloud, [this, devices]() {
        const QHash<QString, Reading> readings = m_cloud->read(devices);
        QMutexLocker done(&m_mutex);
        for (auto it = readings.constBegin(); it != readings.constEnd(); ++it)
            if (it.value().ok || !m_cloudCache.value(it.key()).ok)
                m_cloudCache.insert(it.key(), it.value());
        bool any = false;
        for (const Reading& r : readings)
            any = any || r.ok;
        if (any)
            m_cloudAt = epoch();
        m_cloudBusy = false;
    }, Qt::QueuedConnection);
}

QHash<QString, Reading> XSenseLocal::read(const QVector<Device>& devices) {
    refreshCloud(devices);
    QHash<QString, Reading> cached;
    {
        QMutexLocker lock(&m_mutex);
        if (epoch() - m_cloudAt <= kCloudValidity)
            cached = m_cloudCache;
    }
    QHash<QString, Reading> out;
    for (const Device& d : devices) {
        Reading r = local(d);
        const Reading c = cached.value(d.id);
        if (r.ok && c.ok) {
            // Le local prime champ par champ, le cloud ne fait que completer.
            QJsonObject state = c.state;
            for (auto it = r.state.constBegin(); it != r.state.constEnd(); ++it)
                state.insert(it.key(), it.value());
            r.state = state;
        } else if (c.ok) {
            r = c;
        } else if (!r.ok && !c.error.isEmpty()) {
            r.error += QStringLiteral(" ; cloud : ") + c.error;
        }
        out.insert(d.id, r);
    }
    return out;
}

Result XSenseLocal::setup(const QJsonObject& request) {
    Result result;
    QMetaObject::invokeMethod(m_cloud, [this, &result, &request]() {
        result = m_cloud->setup(request);
    }, Qt::BlockingQueuedConnection);
    if (result.ok) {
        QMutexLocker lock(&m_mutex);
        m_linked = true;
        m_relink = false;
        m_cloudAsked = 0;
    }
    return result;
}

Result XSenseLocal::status() const {
    QJsonArray addresses, nodes;
    for (const QHostAddress& a : QNetworkInterface::allAddresses())
        if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback())
            addresses.append(a.toString());
    for (auto it = m_nodes.constBegin(); it != m_nodes.constEnd(); ++it)
        nodes.append(QJsonObject{{"id", it.key()}, {"model", it->model},
                                 {"entities", QJsonArray::fromStringList(it->entities.keys())}});
    // Le mot de passe MQTT est affiche : il faut le recopier dans l'application.
    QJsonObject mqtt{{"port", mqttPort()}, {"user", "xsense"}, {"password", m_password},
                     {"addresses", addresses}, {"devices", nodes},
                     {"connected", m_broker && m_broker->clients() > 0}};
    if (!m_brokerError.isEmpty())
        mqtt["error"] = m_brokerError;
    return {true, {}, {{"configured", m_linked}, {"relink", m_relink}, {"mqtt", mqtt}}};
}

// Le cloud donne les noms ; la base ajoute ce qu'il n'a pas rendu.
QVector<Found> XSenseLocal::discover(QString* error) {
    QVector<Found> out;
    QString cloudError;
    if (m_linked)
        QMetaObject::invokeMethod(m_cloud, [this, &out, &cloudError]() {
            out = m_cloud->discover(&cloudError);
        }, Qt::BlockingQueuedConnection);
    QStringList known;
    for (const Found& f : out)
        known << kStation + f.params.value("station_sn").toString() + u'_' + f.nativeId;
    for (auto it = m_nodes.constBegin(); it != m_nodes.constEnd(); ++it) {
        if (known.contains(it.key()))
            continue;
        const QString number = it.key().section(u'_', 1);
        const QString station = it.key().section(u'_', 0, 0).mid(kStation.size());
        const QString model = it->model.isEmpty() ? QStringLiteral("capteur") : it->model;
        // ponytail: numero unique par base seulement ; avec deux SBS50, deux
        // capteurs de meme numero se genent. Prefixer alors par la base.
        out.push_back({number, model + u' ' + number, QStringLiteral("sensor"),
                       {QStringLiteral("sensor")},
                       {{"station_sn", station}, {"station_type", kStation}, {"device_type", model}}});
    }
    if (out.isEmpty())
        *error = !cloudError.isEmpty() ? cloudError
                 : QStringLiteral("rien recu de la base : renseigner le serveur MQTT dans l'application "
                                  "X-Sense, ou relier le compte");
    return out;
}

} // namespace morfiot
