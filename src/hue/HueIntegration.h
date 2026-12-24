/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include "morfiot/Http.h"
#include "morfiot/Integration.h"
#include <QPointF>

namespace morfiot {

// Couleur : le modele commun parle teinte/saturation, Hue parle coordonnees CIE xy.
QPointF hueSatToXy(double hue, double sat);              // sat 0..100
void    xyToHueSat(const QPointF& xy, int* hue, int* sat);

// -----------------------------------------------------------------------------
// Philips Hue : API locale CLIP v2 du pont. Appairage par le bouton du pont,
// puis certificat du pont epingle (confiance au premier contact).
// -----------------------------------------------------------------------------
class HueIntegration : public Integration {
    Q_OBJECT
public:
    explicit HueIntegration(QString stateFile, QObject* parent = nullptr);

    QString name() const override { return QStringLiteral("hue"); }
    Result  setup(const QJsonObject& request) override;
    Result  status() const override;
    QVector<Found> discover(QString* error) override;
    QHash<QString, Reading> read(const QVector<Device>& devices) override;
    Result  execute(const Device& device, const QString& capability,
                    const QJsonValue& value) override;
    int     pollSeconds() const override { return 5; }

private:
    HttpReply call(const QByteArray& method, const QString& path, const QByteArray& body = {});
    bool      lights(QHash<QString, Reading>* out, QVector<Found>* found, QString* error);

    QString                m_stateFile;
    QString                m_base;       // "https://192.168.1.x"
    QByteArray             m_key;
    QByteArray             m_certificate;
    QNetworkAccessManager* m_nam = nullptr;
};

} // namespace morfiot
