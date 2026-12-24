/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include "morfbeacon/PresenceConfig.h"

namespace morfiot {

// Detail annonce dans /status. `web_ui` suffit a ce que morfMonitor propose le
// lien vers la page d'administration.
inline void fillAnnouncedDetail(morfbeacon::PresenceConfig& pc) {
    pc.webUiPath = QStringLiteral("/");
    pc.webUiLabel = QStringLiteral("morfIoT");
    pc.webUiDescription = QStringLiteral("Objets connectes : equipements, pieces, commandes");
    pc.apiBasePath = QStringLiteral("/api/v1");
    pc.api = {
        {QStringLiteral("GET"),  QStringLiteral("/api/v1/devices"), QStringLiteral("equipements et etats")},
        {QStringLiteral("POST"), QStringLiteral("/api/v1/devices/{ref}/commands"), QStringLiteral("commander un equipement")},
        {QStringLiteral("GET"),  QStringLiteral("/api/v1/events"), QStringLiteral("evenements recents")},
        {QStringLiteral("GET"),  QStringLiteral("/api/v1/integrations"), QStringLiteral("integrations et leur configuration")},
    };
}

} // namespace morfiot
