/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include "morfiot/Device.h"
#include <QHash>
#include <QObject>

namespace morfiot {

struct Result {
    bool        ok = true;
    QString     error;        // message lisible, sans secret
    QJsonObject data;
    static Result fail(const QString& why) { return {false, why, {}}; }
};

struct Reading {
    bool        ok = false;
    QString     error;
    QJsonObject state;        // unites communes (voir Device.h)
    QStringList capabilities; // vide = inchangees
    QString     type;         // vide = inchange
};

// -----------------------------------------------------------------------------
// Integration : LE point d'extension. Une classe par protocole.
//
// Toutes les methodes sont BLOQUANTES et appelees l'une apres l'autre dans le fil
// propre a l'integration (voir Hub) : pas de concurrence a gerer a l'interieur,
// et un fabricant lent ne fige ni l'API ni les autres. Les objets reseau doivent
// donc etre crees dans ces methodes (ou enfants de `this`), jamais partages.
// -----------------------------------------------------------------------------
class Integration : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    virtual QString name() const = 0;
    virtual void    start() {}
    virtual Result  setup(const QJsonObject& request) = 0;   // appairage, identifiants
    virtual Result  status() const = 0;                      // data : etat de configuration
    virtual QVector<Found> discover(QString* error) = 0;
    // Lecture groupee (cle = Device::id) : certains services cloud comptent les requetes.
    virtual QHash<QString, Reading> read(const QVector<Device>& devices) = 0;
    virtual Result  execute(const Device& device, const QString& capability,
                            const QJsonValue& value) = 0;
    virtual int     pollSeconds() const { return 10; }
    // Verifie a l'ajout que les parametres fournis suffisent.
    virtual Result  accept(const Device&) const { return {}; }
};

} // namespace morfiot
