/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVector>

// -----------------------------------------------------------------------------
// Modele commun : un equipement et ses capacites, quel que soit le fabricant.
// Fonctions pures, testees sans reseau (test/model-test.cpp).
// -----------------------------------------------------------------------------
namespace morfiot {

// Capacites communes. Les unites sont converties par l'integration : un
// consommateur ne voit jamais les echelles propres a un fabricant.
//   switch             booleen
//   brightness         entier 1..100 (%)
//   color_temperature  entier 2000..6500 (kelvins)
//   color              { "h": 0..360, "s": 0..100 }
//   thermostat         consigne 5..25 (degres C), ou null = programme de l'appareil
//   scene              identifiant pris dans state.scenes ([{ "id", "name" }])
//   sensor             lecture seule
//   refresh            relire l'image tout de suite (tout equipement params.camera)
struct Device {
    QString     id;           // UUID stable, jamais reutilise
    QString     ref;          // reference lisible et stable ("salon.lampe")
    QString     name;
    QString     room;
    QString     type;         // light, switch, thermostat, sensor
    QString     integration;  // "tuya", "hue", "tado"
    QString     nativeId;     // identifiant chez le fabricant
    QStringList capabilities;
    QJsonObject params;       // configuration technique, secrets compris : jamais servie

    // Etat d'execution, non persiste.
    QJsonObject state;
    bool        reachable = false;
    QString     error;
    qint64      lastSeen = 0;

    // Vue publique : organisation fonctionnelle et etat. `params` n'y figure pas,
    // sauf l'adresse, qui n'est pas un secret.
    QJsonObject publicJson() const {
        QJsonObject o{{"id", id},           {"ref", ref},   {"name", name},
                      {"room", room},       {"type", type}, {"integration", integration},
                      {"capabilities", QJsonArray::fromStringList(capabilities)},
                      {"state", state},     {"reachable", reachable},
                      {"last_seen", double(lastSeen)}};
        if (!error.isEmpty())
            o["error"] = error;
        // Adresse sur le LAN quand l'equipement en a une (pas derriere un pont) :
        // LanAtlas s'en sert pour le placer sur sa carte.
        const QString address = params.value("ip").toString();
        if (!address.isEmpty())
            o["address"] = address;
        return o;
    }

    QJsonObject storedJson() const {
        return {{"id", id},       {"ref", ref},   {"name", name},
                {"room", room},   {"type", type}, {"integration", integration},
                {"native_id", nativeId},
                {"capabilities", QJsonArray::fromStringList(capabilities)},
                {"params", params}};
    }

    static Device fromStored(const QJsonObject& o) {
        Device d;
        d.id = o.value("id").toString();
        d.ref = o.value("ref").toString();
        d.name = o.value("name").toString();
        d.room = o.value("room").toString();
        d.type = o.value("type").toString();
        d.integration = o.value("integration").toString();
        d.nativeId = o.value("native_id").toString();
        for (const QJsonValue v : o.value("capabilities").toArray())
            d.capabilities << v.toString();
        d.params = o.value("params").toObject();
        return d;
    }
};

inline bool isValidRef(const QString& ref) {
    static const QRegularExpression re(QStringLiteral("^[a-z0-9][a-z0-9._-]{0,63}$"));
    return re.match(ref).hasMatch();
}

// "Salon" + "Lampe d'angle" -> "salon.lampe-d-angle". Accents retires.
inline QString slug(const QString& text) {
    QString out;
    for (const QChar c : text.normalized(QString::NormalizationForm_D).toLower()) {
        if ((c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9'))
            out += c;
        else if (c.category() != QChar::Mark_NonSpacing && !out.isEmpty() && !out.endsWith(u'-'))
            out += u'-';
    }
    while (out.endsWith(u'-'))
        out.chop(1);
    return out.left(30);
}

inline QString uniqueRef(const QString& room, const QString& name, const QStringList& taken) {
    QString base = slug(name);
    if (base.isEmpty())
        base = QStringLiteral("appareil");
    if (!slug(room).isEmpty())
        base = slug(room) + u'.' + base;
    QString ref = base;
    for (int i = 2; taken.contains(ref); ++i)
        ref = base + u'-' + QString::number(i);
    return ref;
}

// Controle d'une commande avant tout envoi a l'appareil. Rend un code d'erreur
// stable, vide si la commande est acceptable.
inline QString checkCommand(const Device& d, const QString& capability, const QJsonValue& value) {
    // Pas une capacite enregistree : les cameras deja ajoutees l'auraient manquee.
    if (capability == QLatin1String("refresh") && d.params.value("camera").toBool())
        return {};
    if (!d.capabilities.contains(capability) || capability == QLatin1String("sensor"))
        return QStringLiteral("unsupported_capability");
    auto within = [](const QJsonValue& v, double min, double max) {
        return v.isDouble() && v.toDouble() >= min && v.toDouble() <= max;
    };
    bool ok = false;
    if (capability == QLatin1String("switch"))
        ok = value.isBool();
    else if (capability == QLatin1String("brightness"))
        ok = within(value, 1, 100);
    else if (capability == QLatin1String("color_temperature"))
        ok = within(value, 2000, 6500);
    else if (capability == QLatin1String("color"))
        ok = within(value.toObject().value("h"), 0, 360)
             && within(value.toObject().value("s"), 0, 100);
    else if (capability == QLatin1String("scene")) {
        // Seules les scenes annoncees par l'appareil : rien d'autre n'atteint le fabricant.
        for (const QJsonValue s : d.state.value("scenes").toArray())
            ok = ok || (value.isString() && s.toObject().value("id") == value);
    }
    else if (capability == QLatin1String("thermostat"))
        ok = value.isNull() || within(value, 5, 25);
    return ok ? QString() : QStringLiteral("out_of_range");
}

// Ce qu'une decouverte propose d'ajouter.
struct Found {
    QString     nativeId;
    QString     name;
    QString     type;
    QStringList capabilities;
    QJsonObject params;       // non secrets (adresse, version)
};

} // namespace morfiot
