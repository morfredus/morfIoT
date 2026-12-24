/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QCryptographicHash>
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSslCertificate>
#include <QSslConfiguration>

namespace morfiot {

struct HttpReply {
    int        status = 0;       // 0 = pas de reponse
    QByteArray body;
    QString    error;
    QByteArray certificate;      // empreinte SHA-256 du certificat presente
};

// Appel HTTP bloquant, pour le fil d'une integration. `pinned` : empreinte d'un
// certificat accepte bien qu'il ne soit pas verifiable (pont Hue, certificat
// propre au fabricant). "*" = accepter et memoriser (appairage uniquement).
inline HttpReply httpCall(QNetworkAccessManager& nam, const QByteArray& method,
                          QNetworkRequest request, const QByteArray& body = {},
                          const QByteArray& pinned = {}) {
    request.setTransferTimeout(8000);
    QNetworkReply* reply = nam.sendCustomRequest(request, method, body);
    HttpReply out;
#if QT_CONFIG(ssl)
    QObject::connect(reply, &QNetworkReply::sslErrors, reply,
                     [reply, pinned, &out](const QList<QSslError>&) {
        const QByteArray seen = reply->sslConfiguration().peerCertificate()
                                    .digest(QCryptographicHash::Sha256).toHex();
        out.certificate = seen;
        if (pinned == "*" || (!pinned.isEmpty() && seen == pinned))
            reply->ignoreSslErrors();
    });
#endif
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    out.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    out.body = reply->readAll();
    if (reply->error() != QNetworkReply::NoError)
        out.error = reply->errorString();
    delete reply;
    return out;
}

} // namespace morfiot
