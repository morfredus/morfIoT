/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include "morfiot/Integration.h"
#include "morfbeacon/IMetricsProvider.h"
#include <QSet>
#include <functional>

class QThread;
class QTimer;

namespace morfiot {

// -----------------------------------------------------------------------------
// Hub : registre des equipements, persistance, evenements, et aiguillage vers les
// integrations. Vit dans le fil principal ; chaque integration a le sien. Les
// reponses reviennent par rappel, toujours dans le fil principal.
// -----------------------------------------------------------------------------
class Hub : public QObject, public morfbeacon::IMetricsProvider {
    Q_OBJECT
public:
    using Done = std::function<void(const Result&)>;

    explicit Hub(QString stateDir, QObject* parent = nullptr);
    ~Hub() override;

    void add(Integration* integration);   // en prend possession
    void start();                         // charge le registre et lance la lecture periodique
    void stop();

    QJsonArray devicesJson(const QString& room, const QString& capability) const;
    const Device* find(const QString& refOrId) const;

    // Rendent un code d'erreur stable, vide en cas de succes.
    QString addDevice(const QJsonObject& request, QString* ref);
    QString updateDevice(const QString& refOrId, const QJsonObject& patch);
    QString removeDevice(const QString& refOrId);

    // Ticket du direct d'une camera (data), demande au fabricant.
    void live(const QString& refOrId, const Done& done);
    void command(const QString& refOrId, const QString& capability, const QJsonValue& value,
                 const Done& done);
    void setup(const QString& integration, const QJsonObject& request, const Done& done);
    void discover(const QString& integration, const Done& done);
    void integrationsStatus(const Done& done);
    QJsonObject eventsSince(qint64 since) const;

    QJsonObject metrics() const override;
    QString     state() const override { return QStringLiteral("ok"); }

private:
    struct Slot {
        Integration* integration = nullptr;
        QThread*     thread = nullptr;
        bool         reading = false;
        qint64       nextRead = 0;
    };

    void post(Slot& slot, std::function<Result()> work, const Done& done);
    void poll();
    void refresh(Slot& slot);
    void event(const QString& kind, const QString& ref, const QString& detail);
    void save() const;
    Device* mutableFind(const QString& refOrId);
    QStringList refs() const;

    QString                m_stateDir;
    QVector<Device>        m_devices;
    QHash<QString, Slot>   m_slots;
    QJsonArray             m_events;
    qint64                 m_seq = 0;
    QTimer*                m_timer = nullptr;
};

} // namespace morfiot
