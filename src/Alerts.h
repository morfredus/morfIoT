/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <functional>

class QNetworkAccessManager;
class QUdpSocket;

namespace morfiot {

// -----------------------------------------------------------------------------
// Alerts : previent morfNotify (capacite "notification", jamais par son nom)
// quand un capteur sonne, faiblit ou se tait. Optionnel : sans morfNotify, rien
// d'autre ne change et l'alerte part des qu'il reapparait.
// -----------------------------------------------------------------------------
class Alerts : public QObject {
    Q_OBJECT
public:
    // devices : vue publique du registre ; stateFile : ce qui a deja ete signale,
    // pour ne pas repeter une alerte a chaque redemarrage ; url : adresse fixe
    // facultative, sinon decouverte par morfBeacon.
    Alerts(std::function<QJsonArray()> devices, QString stateFile, QString url,
           QObject* parent = nullptr);

    void start(quint16 beaconPort);
    void check(qint64 now);   // appelee toutes les 5 s

    static constexpr qint64 kSilence = 30 * 60;   // avant de declarer un capteur muet

private:
    void hear();

    std::function<QJsonArray()> m_devices;
    QString                     m_stateFile;
    QString                     m_url;
    bool                        m_fixed = false;
    bool                        m_sending = false;
    QJsonObject                 m_active;          // ref -> liste des alertes signalees
    QHash<QString, qint64>      m_silentSince;
    QUdpSocket*                 m_socket = nullptr;
    QNetworkAccessManager*      m_nam = nullptr;
};

} // namespace morfiot
