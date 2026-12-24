/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include "morfiot/Hub.h"
#include "morfiot/ServiceConfig.h"

class QTcpServer;
class QTcpSocket;

namespace morfiot {

// -----------------------------------------------------------------------------
// HttpServer : API morfiot/1 et page d'administration (docs/fr/API.md).
// La page n'utilise que l'API : il n'existe pas de second chemin vers le metier.
// -----------------------------------------------------------------------------
class HttpServer : public QObject {
    Q_OBJECT
public:
    HttpServer(ServiceConfig config, Hub* hub, QString portMemory, QObject* parent = nullptr);

    bool    start();
    void    stop();
    quint16 port() const;

private:
    void onSocketReadyRead(QTcpSocket* sock);
    void route(QTcpSocket* sock, const QByteArray& method, const QByteArray& target,
               const QByteArray& body);
    QJsonObject statusJson() const;
    void json(QPointer<QTcpSocket> sock, int code, const QJsonObject& body);
    void send(QTcpSocket* sock, int code, const QByteArray& type, const QByteArray& body);
    Hub::Done replyLater(QTcpSocket* sock);

    ServiceConfig m_config;
    Hub*          m_hub;
    QString       m_portMemory;
    QTcpServer*   m_server;
    QElapsedTimer m_uptime;
};

} // namespace morfiot
