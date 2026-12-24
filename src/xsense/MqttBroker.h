/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QHostAddress>
#include <QObject>
#include <QTcpServer>

class QTcpSocket;

namespace morfiot {

// -----------------------------------------------------------------------------
// Serveur MQTT minimal, pour ce que publie la base X-Sense SBS50 sur le reseau
// local : il RECOIT, il ne redistribue rien. Versions 3.1, 3.1.1 et 5, QoS 0 a 2,
// identifiants obligatoires, testament en cas de coupure. Sans chiffrement : la
// base n'en propose pas.
// -----------------------------------------------------------------------------
class MqttBroker : public QObject {
    Q_OBJECT
public:
    MqttBroker(QByteArray user, QByteArray password, QObject* parent = nullptr);
    bool    listen(const QHostAddress& address, quint16 port);
    quint16 port() const { return m_server.serverPort(); }
    int     clients() const { return m_authenticated; }

signals:
    void message(const QString& topic, const QByteArray& payload);

private:
    struct Client;
    void accept();
    void consume(Client* c);
    bool handle(Client* c, quint8 header, const QByteArray& body);

    QTcpServer m_server;
    QByteArray m_user, m_password;
    int        m_open = 0, m_authenticated = 0;
};

} // namespace morfiot
