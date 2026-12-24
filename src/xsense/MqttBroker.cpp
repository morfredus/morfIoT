/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "xsense/MqttBroker.h"

#include <QTcpSocket>
#include <QTimer>

namespace morfiot {

namespace {
constexpr int kMaxClients = 8;          // une base, quelques outils de diagnostic
constexpr int kMaxPacket = 64 * 1024;   // les annonces font moins de 2 Ko

// Lecteur borne : toute lecture hors du paquet leve `ok` et rend du vide.
struct Reader {
    const QByteArray& data;
    int  pos = 0;
    bool ok = true;
    QByteArray take(int n) {
        if (n < 0 || pos + n > data.size()) { ok = false; return {}; }
        const QByteArray out = data.mid(pos, n);
        pos += n;
        return out;
    }
    quint8  u8()  { const QByteArray b = take(1); return ok ? quint8(b[0]) : 0; }
    quint16 u16() { const quint16 hi = u8(); return quint16(hi << 8 | u8()); }
    QByteArray str() { return take(u16()); }
    // Entier de longueur variable (MQTT), 4 octets au plus.
    int varint() {
        int value = 0;
        for (int shift = 0; shift < 28; shift += 7) {
            const quint8 byte = u8();
            value |= (byte & 0x7f) << shift;
            if (!(byte & 0x80))
                return value;
        }
        ok = false;
        return 0;
    }
};

QByteArray packet(quint8 header, const QByteArray& body) {
    return QByteArray(1, char(header)) + char(body.size()) + body;   // reponses < 128 octets
}
} // namespace

struct MqttBroker::Client {
    QTcpSocket* socket = nullptr;
    QTimer*     silence = nullptr;
    QByteArray  buffer, willPayload;
    QString     willTopic;
    bool        authenticated = false;
    quint8      level = 4;
};

MqttBroker::MqttBroker(QByteArray user, QByteArray password, QObject* parent)
    : QObject(parent), m_server(this), m_user(std::move(user)), m_password(std::move(password)) {
    connect(&m_server, &QTcpServer::newConnection, this, &MqttBroker::accept);
}

bool MqttBroker::listen(const QHostAddress& address, quint16 port) {
    return m_server.listen(address, port);
}

void MqttBroker::accept() {
    while (QTcpSocket* socket = m_server.nextPendingConnection()) {
        if (m_open >= kMaxClients) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        ++m_open;
        auto* c = new Client;
        c->socket = socket;
        c->silence = new QTimer(socket);
        c->silence->setSingleShot(true);
        c->silence->start(10000);   // delai pour se presenter
        connect(c->silence, &QTimer::timeout, socket, &QTcpSocket::abort);
        connect(socket, &QTcpSocket::readyRead, this, [this, c]() { consume(c); });
        // Differe (Qt::QueuedConnection) : sous Linux, disconnectFromHost() peut
        // signaler la coupure pendant que handle() ou consume() utilisent encore
        // `c`, qui serait alors detruit sous leurs pieds.
        connect(socket, &QTcpSocket::disconnected, this, [this, c]() {
            --m_open;
            if (c->authenticated)
                --m_authenticated;
            if (!c->willTopic.isEmpty())
                emit message(c->willTopic, c->willPayload);
            c->socket->deleteLater();
            delete c;
        }, Qt::QueuedConnection);
    }
}

void MqttBroker::consume(Client* c) {
    c->buffer += c->socket->readAll();
    while (c->buffer.size() >= 2) {
        Reader head{c->buffer};
        const quint8 header = head.u8();
        const int length = head.varint();
        if (!head.ok) {
            if (c->buffer.size() < 5)
                return;   // longueur incomplete
            return c->socket->abort();
        }
        if (length > kMaxPacket)
            return c->socket->abort();
        if (c->buffer.size() < head.pos + length)
            return;
        const QByteArray body = c->buffer.mid(head.pos, length);
        c->buffer.remove(0, head.pos + length);
        if (!handle(c, header, body))
            return c->socket->abort();
        if (c->socket->state() != QAbstractSocket::ConnectedState)
            return;
        if (c->silence->interval() > 0)
            c->silence->start();
    }
}

bool MqttBroker::handle(Client* c, quint8 header, const QByteArray& body) {
    const int type = header >> 4;
    Reader r{body};
    if (type == 1) {   // CONNECT
        r.str();                       // "MQTT" ou "MQIsdp"
        c->level = r.u8();
        const quint8 flags = r.u8();
        const quint16 keepAlive = r.u16();
        if (c->level == 5)
            r.take(r.varint());        // proprietes
        r.str();                       // identifiant du client
        QString willTopic;
        QByteArray willPayload, user, password;
        if (flags & 0x04) {
            if (c->level == 5)
                r.take(r.varint());
            willTopic = QString::fromUtf8(r.str());
            willPayload = r.str();
        }
        if (flags & 0x80) user = r.str();
        if (flags & 0x40) password = r.str();
        if (!r.ok || c->authenticated)
            return false;
        const bool allowed = user == m_user && password == m_password;
        const char code = allowed ? '\0' : c->level == 5 ? char(0x86) : char(0x04);
        QByteArray ack = QByteArray(1, '\0') + code;
        if (c->level == 5)
            ack += '\0';
        c->socket->write(packet(0x20, ack));
        if (!allowed) {
            qWarning("morfIoT: connexion MQTT refusee (identifiants) depuis %s",
                     qPrintable(c->socket->peerAddress().toString()));
            c->socket->disconnectFromHost();
            return true;
        }
        c->authenticated = true;
        ++m_authenticated;
        c->willTopic = willTopic;
        c->willPayload = willPayload;
        // 1,5 fois le rythme annonce, comme le prevoit MQTT ; 0 = pas de limite.
        c->silence->setInterval(keepAlive * 1500);
        if (!keepAlive)
            c->silence->stop();
        return true;
    }
    if (!c->authenticated)
        return false;

    switch (type) {
    case 3: {   // PUBLISH
        const int qos = (header >> 1) & 3;
        const QString topic = QString::fromUtf8(r.str());
        const QByteArray id = qos ? r.take(2) : QByteArray();
        if (c->level == 5)
            r.take(r.varint());
        const QByteArray payload = r.take(body.size() - r.pos);
        if (!r.ok || qos == 3)
            return false;
        if (qos == 1) c->socket->write(packet(0x40, id));
        if (qos == 2) c->socket->write(packet(0x50, id));
        emit message(topic, payload);
        return true;
    }
    case 6:     // PUBREL
        c->socket->write(packet(0x70, body.left(2)));
        return true;
    case 8: {   // SUBSCRIBE : acquitter, rien ne sera jamais envoye
        const QByteArray id = r.take(2);
        if (c->level == 5)
            r.take(r.varint());
        QByteArray codes;
        while (r.ok && r.pos < body.size() && codes.size() < 100) {
            r.str();
            codes += char(r.u8() & 3);
        }
        QByteArray ack = id;
        if (c->level == 5)
            ack += '\0';
        c->socket->write(packet(0x90, ack + codes));
        return r.ok;
    }
    case 10: {  // UNSUBSCRIBE
        c->socket->write(packet(0xB0, body.left(2)));
        return true;
    }
    case 12:    // PINGREQ
        c->socket->write(packet(0xD0, {}));
        return true;
    case 14:    // DISCONNECT : depart volontaire, pas de testament
        c->willTopic.clear();
        c->socket->disconnectFromHost();
        return true;
    default:
        return true;
    }
}

} // namespace morfiot
