/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include "xsense/XSenseIntegration.h"

#include <QDateTime>
#include <QMutex>

class QThread;

namespace morfiot {

class MqttBroker;

// -----------------------------------------------------------------------------
// X-Sense, local d'abord.
//
// La base SBS50 (option "Connect to Home Assistant" de l'application) publie ses
// detecteurs vers le serveur MQTT de morfIoT : ces valeurs priment. Le service en
// ligne (XSenseIntegration) ne fait que completer ce que la base ne publie pas.
//
// Il vit sur SON fil et n'est jamais attendu pendant une lecture : un cloud lent
// ou absent ne retarde pas une alarme locale.
// -----------------------------------------------------------------------------
class XSenseLocal : public Integration {
    Q_OBJECT
public:
    XSenseLocal(XSenseIntegration* cloud, bool cloudLinked, QString stateDir, quint16 mqttPort);
    ~XSenseLocal() override;

    QString name() const override { return QStringLiteral("xsense"); }
    void    start() override;
    Result  setup(const QJsonObject& request) override;
    Result  status() const override;
    QVector<Found> discover(QString* error) override;
    QHash<QString, Reading> read(const QVector<Device>& devices) override;
    // Deux commandes, pour les cameras : "refresh" force la relecture du cloud,
    // "live" demande le ticket du direct.
    Result  execute(const Device& device, const QString& capability, const QJsonValue&) override {
        if (capability == QLatin1String("live") && m_linked) {
            Result result;
            QMetaObject::invokeMethod(m_cloud, [this, &result, &device, &capability]() {
                result = m_cloud->execute(device, capability, {});
            }, Qt::BlockingQueuedConnection);
            return result;
        }
        if (capability != QLatin1String("refresh"))
            return Result::fail(QStringLiteral("capteur en lecture seule"));
        if (!m_linked)
            return Result::fail(QStringLiteral("compte X-Sense non relie"));
        m_cloudAsked = 0;
        return {};
    }
    int     pollSeconds() const override { return 2; }

    quint16 mqttPort() const;
    void    receive(const QString& topic, const QByteArray& payload);

private:
    // `topic` : ou lire la valeur. `field` : sa cle quand le message est un objet.
    struct Entity { QString deviceClass, field, on, topic; bool ternary = false; };
    struct Node {
        QString model;
        qint64  seen = 0;
        bool    online = true;
        QHash<QString, Entity>     entities;
        QHash<QString, QByteArray> payloads;   // par sujet d'etat
    };

    Reading local(const Device& d) const;
    void    refreshCloud(const QVector<Device>& devices);

    XSenseIntegration*   m_cloud;
    QThread*             m_thread = nullptr;
    MqttBroker*          m_broker = nullptr;
    QString              m_stateDir, m_password, m_brokerError;
    quint16              m_port;
    QHash<QString, Node>    m_nodes;       // "SBS50<serie>_<numero>"
    QHash<QString, QString> m_stations;    // "SBS50<serie>" -> online / offline
    QJsonObject          m_seenTopics;     // dernier message par sujet, pour le diagnostic
    bool                 m_linked;
    bool                 m_relink = false;   // session a renouveler pour les cameras

    QMutex                   m_mutex;      // protege les quatre champs ci-dessous
    QHash<QString, Reading>  m_cloudCache;
    qint64                   m_cloudAt = 0;
    bool                     m_cloudBusy = false;
    qint64                   m_cloudAsked = 0;
};

} // namespace morfiot
