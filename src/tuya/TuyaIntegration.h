/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include "morfiot/Integration.h"
#include <QSet>
#include <QMutex>

class TuyaListener;

namespace morfiot {

// -----------------------------------------------------------------------------
// Tuya en local, protocole LAN 3.5 (session AES-GCM sur TCP 6668), sans cloud.
// Chaque appareil demande sa "local key", obtenue une fois aupres de Tuya
// (assistant tinytuya) et importee par setup().
// -----------------------------------------------------------------------------
class TuyaIntegration : public Integration {
    Q_OBJECT
public:
    // listen=false : pas d'ecoute UDP (tests).
    TuyaIntegration(QString stateFile, bool listen, QObject* parent = nullptr);

    QString name() const override { return QStringLiteral("tuya"); }
    void    start() override;
    Result  setup(const QJsonObject& request) override;
    Result  status() const override;
    QVector<Found> discover(QString* error) override;
    QHash<QString, Reading> read(const QVector<Device>& devices) override;
    Result  execute(const Device& device, const QString& capability,
                    const QJsonValue& value) override;
    Result  accept(const Device& device) const override;

private:
    QByteArray keyFor(const Device& device) const;
    bool       resolve(const Device& device, QString* host, QString* error) const;

    QString         m_stateFile;
    bool            m_listen;
    TuyaListener*   m_listener = nullptr;
    mutable QMutex  m_mutex;      // accept() est appele depuis le fil principal
    QJsonObject     m_keys;       // deviceId -> local key
    QSet<QString>   m_logged;     // appareils dont les datapoints sont deja au journal
};

} // namespace morfiot
