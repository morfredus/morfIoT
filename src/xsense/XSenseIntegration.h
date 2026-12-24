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
// Capteurs X-Sense (fumee, CO, chaleur, eau, temperature...), en LECTURE SEULE,
// par le service en ligne de l'application X-Sense.
//
// Il n'existe pas d'interface officielle : celle-ci suit ce que fait le projet
// libre python-xsense (MIT) et peut cesser de fonctionner sans preavis. Les
// valeurs sont relues toutes les minutes : ce n'est PAS un dispositif d'alerte,
// les sirenes et l'application X-Sense le restent.
//
// Le mot de passe sert une fois et n'est pas enregistre ; seul le jeton de
// session l'est.
// -----------------------------------------------------------------------------
class XSenseIntegration : public Integration {
    Q_OBJECT
public:
    // Les trois adresses ne sont remplacees que par les tests ; vides ailleurs
    // que `apiBase`, elles se deduisent de la region que le service annonce.
    XSenseIntegration(QString stateFile, QString apiBase, QString cognitoBase = {},
                      QString shadowBase = {}, QObject* parent = nullptr);

    QString name() const override { return QStringLiteral("xsense"); }
    Result  setup(const QJsonObject& request) override;
    Result  status() const override;
    QVector<Found> discover(QString* error) override;
    QHash<QString, Reading> read(const QVector<Device>& devices) override;
    Result  execute(const Device&, const QString&, const QJsonValue&) override {
        return Result::fail(QStringLiteral("capteur en lecture seule"));
    }
    int     pollSeconds() const override { return 60; }

private:
    using Params = QList<QPair<QString, QString>>;
    QJsonValue  call(const QString& code, const Params& params, QString* error);
    QJsonObject cognito(const QByteArray& target, const QJsonObject& body, QString* error);
    bool        clientInfo(QString* error);
    bool        session(QString* error);          // jeton d'acces valide
    bool        awsKeys(QString* error);
    // Etat rapporte d'un "shadow" ; vide avec *missing si la page n'existe pas.
    QJsonObject shadow(const QString& region, const QString& thing, const QString& page,
                       bool* missing, QString* error);
    HttpReply   send(const QByteArray& method, const QNetworkRequest& request,
                     const QByteArray& body = {});

    QString    m_stateFile, m_apiBase, m_cognitoBase, m_shadowBase;
    QString    m_email, m_refresh, m_userId;
    QString    m_clientId, m_region, m_pool, m_access;
    QByteArray m_clientSecret, m_keyId, m_secretKey, m_sessionToken;
    qint64     m_accessUntil = 0, m_keysUntil = 0;
    QNetworkAccessManager* m_nam = nullptr;
};

} // namespace morfiot
