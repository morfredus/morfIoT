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

    // Adresses du service video, remplacees par les seuls tests.
    void setCameraEndpoints(const QString& ipc, const QString& addx) {
        m_ipcBase = ipc;
        m_addxBase = addx;
    }

    QString name() const override { return QStringLiteral("xsense"); }
    Result  setup(const QJsonObject& request) override;
    Result  status() const override;
    QVector<Found> discover(QString* error) override;
    QHash<QString, Reading> read(const QVector<Device>& devices) override;
    // "live" sur une camera : ticket du direct (XSenseCamera.cpp). Rien d'autre.
    Result  execute(const Device& device, const QString& capability, const QJsonValue&) override;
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
    // Cameras (XSenseCamera.cpp).
    struct CameraToken { QString value, country, language; };
    bool        cameraToken(const QString& node, QString* error);
    QJsonObject cameraCall(const QString& node, const QString& endpoint, QJsonObject body,
                           QString* error);
    void        findCameras(const QStringList& nodes, QVector<Found>* out);
    void        readCameras(const QVector<Device>& cameras, QHash<QString, Reading>* out);
    HttpReply   send(const QByteArray& method, const QNetworkRequest& request,
                     const QByteArray& body = {});

    QString    m_stateFile, m_apiBase, m_cognitoBase, m_shadowBase;
    QString    m_email, m_refresh, m_userId;
    // Version de l'application X-Sense imitee. La session est liee a son
    // identifiant client : un compte relie en "1220" le reste (capteurs) tant
    // qu'il n'est pas relie de nouveau ; la video n'accepte que "1400".
    QString    m_app = QStringLiteral("1400");
    QString    m_clientId, m_region, m_pool, m_access;
    QByteArray m_clientSecret, m_keyId, m_secretKey, m_sessionToken;
    qint64     m_accessUntil = 0, m_keysUntil = 0;
    QNetworkAccessManager* m_nam = nullptr;
    QString    m_ipcBase = QStringLiteral("https://ipc.x-sense-iot.com"), m_addxBase;
    QHash<QString, CameraToken> m_cameraTokens;
};

} // namespace morfiot
