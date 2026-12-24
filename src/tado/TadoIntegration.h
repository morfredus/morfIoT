/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include "morfiot/Http.h"
#include "morfiot/Integration.h"

namespace morfiot {

// -----------------------------------------------------------------------------
// Tado par le cloud. Deux gammes, deux API : V3 (zones, my.tado.com) et Tado X
// ("LINE_X", pieces, hops.tado.com). La maison dit a laquelle elle appartient.
//
// Tado limite fortement les requetes (100 par jour sans abonnement) : toutes les
// zones sont lues en UN appel, toutes les 30 minutes, plus une relecture apres
// chaque commande.
// -----------------------------------------------------------------------------
class TadoIntegration : public Integration {
    Q_OBJECT
public:
    TadoIntegration(QString stateFile, QString authBase, QString apiBase,
                    QString hopsBase, QObject* parent = nullptr);

    QString name() const override { return QStringLiteral("tado"); }
    Result  setup(const QJsonObject& request) override;
    Result  status() const override;
    QVector<Found> discover(QString* error) override;
    QHash<QString, Reading> read(const QVector<Device>& devices) override;
    Result  execute(const Device& device, const QString& capability,
                    const QJsonValue& value) override;
    int     pollSeconds() const override { return 1800; }

private:
    HttpReply token(const QByteArray& form);
    bool      remember(const QJsonObject& tokens);
    bool      save() const;
    bool      isLineX();
    HttpReply api(const QByteArray& method, const QString& path, const QByteArray& body = {});

    QString    m_stateFile, m_authBase, m_apiBase, m_hopsBase;
    QString    m_refresh, m_access, m_deviceCode;
    qint64     m_accessUntil = 0;
    int        m_home = 0;
    int        m_lineX = -1;   // -1 : gamme pas encore demandee
    QNetworkAccessManager* m_nam = nullptr;
};

} // namespace morfiot
