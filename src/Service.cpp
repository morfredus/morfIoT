/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "morfiot/Service.h"
#include "Alerts.h"
#include "morfiot/HttpServer.h"
#include "morfiot/Hub.h"
#include "morfiot/Paths.h"
#include "morfiot/Version.h"
#include "hue/HueIntegration.h"
#include "tado/TadoIntegration.h"
#include "xsense/XSenseLocal.h"
#include "tuya/TuyaIntegration.h"

#include "morfbeacon/Heartbeat.h"
#include "morfbeacon/PresenceConfig.h"

#include <QDir>

namespace morfiot {

Service::Service(ServiceConfig config, QObject* parent)
    : QObject(parent), m_config(std::move(config)), m_http(nullptr) {
    const QDir state(Paths::stateDir(QStringLiteral("morfiot")));
    m_hub = new Hub(state.path(), this);

    // >>> Nouvelle integration : une classe (voir Integration.h) et une ligne ici.
    if (m_config.enabled("tuya"))
        m_hub->add(new TuyaIntegration(state.filePath("tuya.json"),
                                       m_config.integrations.value("tuya").toObject()
                                           .value("listen").toBool(true)));
    if (m_config.enabled("hue"))
        m_hub->add(new HueIntegration(state.filePath("hue.json")));
    if (m_config.enabled("tado")) {
        const QJsonObject t = m_config.integrations.value("tado").toObject();
        m_hub->add(new TadoIntegration(
            state.filePath("tado.json"),
            t.value("auth_base").toString("https://login.tado.com/oauth2"),
            t.value("api_base").toString("https://my.tado.com/api/v2"),
            t.value("hops_base").toString("https://hops.tado.com")));
    }

    if (m_config.enabled("xsense")) {
        const QJsonObject x = m_config.integrations.value("xsense").toObject();
        auto* cloud = new XSenseIntegration(
            state.filePath("xsense.json"),
            x.value("api_base").toString("https://api.x-sense-iot.com"));
        const bool linked = cloud->status().data.value("configured").toBool();
        m_hub->add(new XSenseLocal(cloud, linked, state.absolutePath(),
                                   static_cast<quint16>(x.value("mqtt_port").toInt(1883))));
    }

    if (m_config.alerts.value("enabled").toBool(true)) {
        Hub* hub = m_hub;
        auto* alerts = new Alerts([hub]() { return hub->devicesJson({}, {}); },
                                  state.filePath("alerts.json"),
                                  m_config.alerts.value("url").toString(), this);
        alerts->start(m_config.beaconUdpPort);
    }

    m_http = new HttpServer(m_config, m_hub, state.filePath("http.port"), this);
}

Service::~Service() = default;

bool Service::start() {
    m_hub->start();
    const bool httpOk = (m_config.httpPort == 0) || m_http->start();

    if (m_config.beaconEnabled) {
        morfbeacon::PresenceConfig pc;
        pc.appName             = m_config.appName;
        pc.version             = morfiot::version();
        pc.instanceId          = m_config.instanceId;
        pc.udpPort             = m_config.beaconUdpPort;
        pc.broadcastIntervalMs = m_config.beaconIntervalMs;
        pc.statusPort          = m_http->port();   // port REELLEMENT obtenu
        pc.statusBindAddress   = m_config.bindAddress;
        pc.capabilities        = {QStringLiteral("iot_control"), QStringLiteral("web_ui")};

        m_heartbeat = new morfbeacon::Heartbeat(pc, m_hub, this);
        m_heartbeat->start();
    }
    return httpOk;
}

void Service::stop() {
    if (m_heartbeat)
        m_heartbeat->stop();
    m_http->stop();
    m_hub->stop();
}

quint16 Service::httpPort() const { return m_http->port(); }
Hub*    Service::hub() const      { return m_hub; }

} // namespace morfiot
