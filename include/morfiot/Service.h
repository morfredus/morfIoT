/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QObject>
#include "morfiot/ServiceConfig.h"

namespace morfbeacon { class Heartbeat; }

namespace morfiot {

class Hub;
class HttpServer;

// -----------------------------------------------------------------------------
// Service : facade qui cable tout a partir d'une ServiceConfig.
//
//   config JSON
//     -> integrations -> Hub (registre, etats, commandes)
//     -> HttpServer (API et page d'administration)
//     -> morfbeacon::Heartbeat (annonce de presence sur le LAN)
//
// Seul objet manipule par le demon (service/main.cpp).
// -----------------------------------------------------------------------------
class Service : public QObject {
    Q_OBJECT
public:
    explicit Service(ServiceConfig config, QObject* parent = nullptr);
    ~Service() override;

    bool start();
    void stop();

    quint16     httpPort() const;
    
    Hub* hub() const;

private:
    ServiceConfig          m_config;
    Hub*                   m_hub;
    HttpServer*            m_http;
    morfbeacon::Heartbeat* m_heartbeat = nullptr;
};

} // namespace morfiot
