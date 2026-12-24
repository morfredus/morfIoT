/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QString>
#include <QJsonObject>
#include <QJsonValue>
#include <QtGlobal>

namespace morfiot {

// -----------------------------------------------------------------------------
// ServiceConfig : configuration complete du service. Charge depuis un fichier
// JSON (voir config/morfiot.example.json).
//
// >>> A ADAPTER : ajoutez ici les reglages globaux propres a votre service. <<<
// -----------------------------------------------------------------------------
struct ServiceConfig {
    QString appName    = QStringLiteral("morfIoT");
    QString instanceId;                              // defaut = appName@hostname

    // Port prefere. S'il est occupe, un autre est pris et annonce par morfBeacon
    // (voir morfbeacon/PortAllocator.h).
    quint16 httpPort    = 8796;                      // 0 => pas de serveur HTTP
    QString bindAddress = QStringLiteral("0.0.0.0");

    // Annonce de presence sur le LAN via morfBeacon.
    bool    beaconEnabled    = true;
    quint16 beaconUdpPort    = 45454;                // port du parc morfSystem
    int     beaconIntervalMs = 15000;

    // Reglages propres a chaque integration : { "tuya": {"enabled": true}, ... }.
    // Une integration absente est activee.
    QJsonObject integrations;
    QJsonObject alerts;          // {"enabled": true, "url": ""} : vers morfNotify

    bool enabled(const QString& name) const {
        return integrations.value(name).toObject().value("enabled").toBool(true);
    }

    static ServiceConfig fromJson(const QJsonObject& root) {
        ServiceConfig c;
        if (root.contains("app_name"))     c.appName     = root.value("app_name").toString(c.appName);
        if (root.contains("instance_id"))  c.instanceId  = root.value("instance_id").toString();
        if (root.contains("http_port"))    c.httpPort    = static_cast<quint16>(root.value("http_port").toInt(c.httpPort));
        if (root.contains("bind_address")) c.bindAddress = root.value("bind_address").toString(c.bindAddress);

        const QJsonObject beacon = root.value("beacon").toObject();
        if (beacon.contains("enabled"))     c.beaconEnabled    = beacon.value("enabled").toBool(c.beaconEnabled);
        if (beacon.contains("udp_port"))    c.beaconUdpPort    = static_cast<quint16>(beacon.value("udp_port").toInt(c.beaconUdpPort));
        if (beacon.contains("interval_ms")) c.beaconIntervalMs = beacon.value("interval_ms").toInt(c.beaconIntervalMs);

        c.integrations = root.value("integrations").toObject();
        c.alerts = root.value("alerts").toObject();
        return c;
    }
};

} // namespace morfiot
