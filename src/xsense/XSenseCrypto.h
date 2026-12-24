/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QPair>
#include <QString>

// -----------------------------------------------------------------------------
// Les calculs qu'exige le service X-Sense, hebergé chez Amazon : connexion SRP
// (Cognito) et signature des requetes (SigV4). Fonctions pures, verifiees contre
// des valeurs de reference dans test/xsense-test.cpp. Pas d'OpenSSL a livrer.
// -----------------------------------------------------------------------------
namespace morfiot::xsense {

// Echange SRP "sans mot de passe transmis" : A part au service, qui rend B et un
// sel ; la signature prouve que le mot de passe est connu.
class Srp {
public:
    explicit Srp(const QByteArray& randomA);   // 128 octets aleatoires
    QByteArray publicA() const { return m_publicHex; }
    // Vide si les valeurs rendues par le service sont inexploitables.
    QByteArray signature(const QString& poolName, const QString& userId, const QString& password,
                         const QByteArray& saltHex, const QByteArray& serverBHex,
                         const QByteArray& secretBlock, const QByteArray& timestamp) const;
private:
    QByteArray m_a, m_publicHex;
};

// Format impose par Cognito, en anglais quelle que soit la langue de la machine.
QByteArray cognitoTimestamp(const QDateTime& utc);

QByteArray hmacSha256(const QByteArray& key, const QByteArray& message);

// En-tete Authorization d'une requete GET signee (service "iotdata"). `headers` :
// noms en minuscules, tries par ordre alphabetique, x-amz-date compris.
QByteArray sigV4Get(const QByteArray& path, const QByteArray& query,
                    const QList<QPair<QByteArray, QByteArray>>& headers, const QByteArray& keyId,
                    const QByteArray& secret, const QByteArray& region, const QByteArray& amzDate);

} // namespace morfiot::xsense
