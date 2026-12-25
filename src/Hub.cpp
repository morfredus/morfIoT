/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "morfiot/Hub.h"
#include "morfiot/SecretFile.h"

#include <QDateTime>
#include <QDir>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <memory>

namespace morfiot {

namespace {
constexpr int kMaxEvents = 500;
qint64 now() { return QDateTime::currentSecsSinceEpoch(); }

void applyCommand(QJsonObject& state, const QString& capability, const QJsonValue& value) {
    if (capability == QLatin1String("refresh"))
        return;   // rien a memoriser : la relecture suit
    if (capability == QLatin1String("switch")) {
        state["on"] = value;
    } else if (capability == QLatin1String("thermostat")) {
        if (!value.isNull()) {
            state["target"] = value;
            state["on"] = true;
        }
    } else {
        state[capability] = value;
        if (capability == QLatin1String("color"))
            state["mode"] = "color";
        else if (capability == QLatin1String("color_temperature"))
            state["mode"] = "white";
    }
}
}

Hub::Hub(QString stateDir, QObject* parent)
    : QObject(parent), m_stateDir(std::move(stateDir)), m_timer(new QTimer(this)) {
    connect(m_timer, &QTimer::timeout, this, &Hub::poll);
}

Hub::~Hub() { stop(); }

void Hub::add(Integration* integration) {
    Slot slot;
    slot.integration = integration;
    slot.thread = new QThread(this);
    integration->setParent(nullptr);
    integration->moveToThread(slot.thread);
    m_slots.insert(integration->name(), slot);
}

void Hub::start() {
    const QJsonObject root = readJsonFile(QDir(m_stateDir).filePath("devices.json"));
    for (const QJsonValue v : root.value("devices").toArray())
        m_devices.push_back(Device::fromStored(v.toObject()));
    for (Slot& s : m_slots) {
        s.thread->start();
        Integration* i = s.integration;
        QMetaObject::invokeMethod(i, [i]() { i->start(); }, Qt::QueuedConnection);
    }
    m_timer->start(1000);
    poll();
}

void Hub::stop() {
    m_timer->stop();
    for (Slot& s : m_slots) {
        if (!s.integration)
            continue;
        // Detruire l'integration dans SON fil : ses sockets y vivent.
        if (s.thread->isRunning()) {
            s.integration->deleteLater();
            s.thread->requestInterruption();
            s.thread->quit();
            s.thread->wait();
        } else {
            delete s.integration;
        }
        s.integration = nullptr;
    }
}

void Hub::post(Slot& slot, std::function<Result()> work, const Done& done) {
    Integration* i = slot.integration;
    QMetaObject::invokeMethod(i, [this, work, done]() {
        const Result r = work();
        QMetaObject::invokeMethod(this, [done, r]() { done(r); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Hub::poll() {
    for (auto it = m_slots.begin(); it != m_slots.end(); ++it) {
        if (!it->reading && now() >= it->nextRead)
            refresh(it.value());
    }
}

void Hub::refresh(Slot& slot) {
    QVector<Device> mine;
    for (const Device& d : m_devices)
        if (d.integration == slot.integration->name())
            mine.push_back(d);
    if (mine.isEmpty())
        return;

    slot.reading = true;
    Integration* i = slot.integration;
    const QString name = i->name();
    auto readings = std::make_shared<QHash<QString, Reading>>();
    post(slot,
         [i, mine, readings]() { *readings = i->read(mine); return Result{}; },
         [this, name, readings](const Result&) {
             Slot& s = m_slots[name];
             s.reading = false;
             s.nextRead = now() + s.integration->pollSeconds();
             bool changedShape = false;
             for (auto it = readings->constBegin(); it != readings->constEnd(); ++it) {
                 Device* d = mutableFind(it.key());
                 if (!d)
                     continue;   // supprime pendant la lecture
                 const Reading& r = it.value();
                 if (!r.ok) {
                     if (d->reachable || d->error != r.error)
                         event("unreachable", d->ref, r.error);
                     d->reachable = false;
                     d->error = r.error;
                     continue;
                 }
                 // Une alarme qui se declenche merite sa propre ligne au journal.
                 if (r.state.value("alarm").toBool() && !d->state.value("alarm").toBool())
                     event("alarm", d->ref, {});
                 if (!d->reachable)
                     event("reachable", d->ref, {});
                 else {
                     // L'adresse d'une vignette est re-signee a chaque lecture :
                     // ce n'est pas un changement d'etat.
                     QJsonObject before = d->state, after = r.state;
                     before.remove(QStringLiteral("image"));
                     after.remove(QStringLiteral("image"));
                     if (before != after)
                         event("state", d->ref, {});
                 }
                 d->reachable = true;
                 d->error.clear();
                 d->state = r.state;
                 d->lastSeen = now();
                 if (!r.capabilities.isEmpty() && r.capabilities != d->capabilities) {
                     d->capabilities = r.capabilities;
                     changedShape = true;
                 }
                 if (!r.type.isEmpty() && r.type != d->type) {
                     d->type = r.type;
                     changedShape = true;
                 }
             }
             if (changedShape)
                 save();
         });
}

const Device* Hub::find(const QString& refOrId) const {
    for (const Device& d : m_devices)
        if (d.ref == refOrId || d.id == refOrId)
            return &d;
    return nullptr;
}

Device* Hub::mutableFind(const QString& refOrId) {
    return const_cast<Device*>(find(refOrId));
}

QStringList Hub::refs() const {
    QStringList out;
    for (const Device& d : m_devices)
        out << d.ref;
    return out;
}

QJsonArray Hub::devicesJson(const QString& room, const QString& capability) const {
    QJsonArray out;
    for (const Device& d : m_devices) {
        if (!room.isEmpty() && d.room.compare(room, Qt::CaseInsensitive) != 0)
            continue;
        if (!capability.isEmpty() && !d.capabilities.contains(capability))
            continue;
        out.append(d.publicJson());
    }
    return out;
}

QString Hub::addDevice(const QJsonObject& request, QString* ref) {
    Device d = Device::fromStored(request);
    if (!m_slots.contains(d.integration))
        return QStringLiteral("unknown_integration");
    if (d.nativeId.isEmpty())
        return QStringLiteral("missing_native_id");
    for (const Device& other : m_devices)
        if (other.integration == d.integration && other.nativeId == d.nativeId)
            return QStringLiteral("already_registered");
    const Result accepted = m_slots[d.integration].integration->accept(d);
    if (!accepted.ok)
        return accepted.error;

    d.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (d.name.isEmpty())
        d.name = d.nativeId;
    if (d.type.isEmpty())
        d.type = QStringLiteral("switch");
    if (d.capabilities.isEmpty())
        d.capabilities << QStringLiteral("switch");
    if (d.ref.isEmpty())
        d.ref = uniqueRef(d.room, d.name, refs());
    else if (!isValidRef(d.ref) || refs().contains(d.ref))
        return QStringLiteral("invalid_ref");

    m_devices.push_back(d);
    save();
    event("added", d.ref, d.integration);
    m_slots[d.integration].nextRead = 0;   // lire tout de suite
    if (ref)
        *ref = d.ref;
    return {};
}

QString Hub::updateDevice(const QString& refOrId, const QJsonObject& patch) {
    Device* d = mutableFind(refOrId);
    if (!d)
        return QStringLiteral("unknown_device");
    if (patch.contains("ref")) {
        const QString ref = patch.value("ref").toString();
        if (ref != d->ref && (!isValidRef(ref) || refs().contains(ref)))
            return QStringLiteral("invalid_ref");
        d->ref = ref;
    }
    if (patch.contains("name") && !patch.value("name").toString().trimmed().isEmpty())
        d->name = patch.value("name").toString().trimmed();
    if (patch.contains("room"))
        d->room = patch.value("room").toString().trimmed();
    if (patch.contains("type"))
        d->type = patch.value("type").toString(d->type);
    if (patch.contains("params")) {
        // Fusion : corriger une adresse ne doit pas obliger a ressaisir la cle.
        const QJsonObject params = patch.value("params").toObject();
        for (auto it = params.constBegin(); it != params.constEnd(); ++it)
            d->params.insert(it.key(), it.value());
        m_slots[d->integration].nextRead = 0;
    }
    save();
    event("updated", d->ref, {});
    return {};
}

QString Hub::removeDevice(const QString& refOrId) {
    for (int i = 0; i < m_devices.size(); ++i) {
        if (m_devices[i].ref != refOrId && m_devices[i].id != refOrId)
            continue;
        const QString ref = m_devices[i].ref;
        m_devices.removeAt(i);
        save();
        event("removed", ref, {});
        return {};
    }
    return QStringLiteral("unknown_device");
}

void Hub::command(const QString& refOrId, const QString& capability, const QJsonValue& value,
                  const Done& done) {
    const Device* d = find(refOrId);
    if (!d)
        return done(Result::fail(QStringLiteral("unknown_device")));
    const QString refused = checkCommand(*d, capability, value);
    if (!refused.isEmpty())
        return done(Result::fail(refused));
    if (!m_slots.contains(d->integration))
        return done(Result::fail(QStringLiteral("unknown_integration")));

    Slot& slot = m_slots[d->integration];
    Integration* i = slot.integration;
    const Device copy = *d;
    post(slot,
         [i, copy, capability, value]() { return i->execute(copy, capability, value); },
         [this, copy, capability, value, done](const Result& r) {
             // Refleter tout de suite la commande acceptee : sinon la page relit
             // l'ancien etat et le bouton renvoie le meme ordre au clic suivant.
             Device* target = r.ok ? mutableFind(copy.id) : nullptr;
             if (target)
                 applyCommand(target->state, capability, value);
             event(r.ok ? "command" : "command_failed", copy.ref,
                   r.ok ? capability : capability + " : " + r.error);
             if (m_slots.contains(copy.integration))
                 m_slots[copy.integration].nextRead = 0;   // relire l'etat reel
             done(r);
         });
}

void Hub::live(const QString& refOrId, const Done& done) {
    const Device* d = find(refOrId);
    if (!d)
        return done(Result::fail(QStringLiteral("unknown_device")));
    if (!d->params.value("camera").toBool() || !m_slots.contains(d->integration))
        return done(Result::fail(QStringLiteral("unsupported_capability")));
    Integration* i = m_slots[d->integration].integration;
    const Device copy = *d;
    event("command", copy.ref, "live");
    post(m_slots[d->integration],
         [i, copy]() { return i->execute(copy, QStringLiteral("live"), {}); }, done);
}

void Hub::setup(const QString& integration, const QJsonObject& request, const Done& done) {
    if (!m_slots.contains(integration))
        return done(Result::fail(QStringLiteral("unknown_integration")));
    Slot& slot = m_slots[integration];
    Integration* i = slot.integration;
    post(slot, [i, request]() { return i->setup(request); }, done);
}

void Hub::discover(const QString& integration, const Done& done) {
    if (!m_slots.contains(integration))
        return done(Result::fail(QStringLiteral("unknown_integration")));
    Slot& slot = m_slots[integration];
    Integration* i = slot.integration;
    QStringList known;
    for (const Device& d : m_devices)
        if (d.integration == integration)
            known << d.nativeId;
    post(slot, [i, known]() {
        QString error;
        QJsonArray found;
        for (const Found& f : i->discover(&error))
            found.append(QJsonObject{{"native_id", f.nativeId}, {"name", f.name},
                                     {"type", f.type},
                                     {"capabilities", QJsonArray::fromStringList(f.capabilities)},
                                     {"params", f.params},
                                     {"registered", known.contains(f.nativeId)}});
        if (!error.isEmpty())
            return Result::fail(error);
        return Result{true, {}, {{"devices", found}}};
    }, done);
}

void Hub::integrationsStatus(const Done& done) {
    if (m_slots.isEmpty())
        return done(Result{true, {}, {{"integrations", QJsonArray()}}});
    auto list = std::make_shared<QJsonArray>();
    auto pending = std::make_shared<int>(m_slots.size());
    for (Slot& s : m_slots) {
        Integration* i = s.integration;
        const QString name = i->name();
        post(s, [i]() { return i->status(); }, [name, list, pending, done](const Result& r) {
            QJsonObject o = r.data;
            o["name"] = name;
            list->append(o);
            if (--*pending == 0)
                done(Result{true, {}, {{"integrations", *list}}});
        });
    }
}

QJsonObject Hub::eventsSince(qint64 since) const {
    QJsonArray out;
    for (const QJsonValue v : m_events)
        if (v.toObject().value("seq").toDouble() > double(since))
            out.append(v);
    return {{"events", out}, {"last_seq", double(m_seq)}};
}

void Hub::event(const QString& kind, const QString& ref, const QString& detail) {
    QJsonObject e{{"seq", double(++m_seq)}, {"ts", double(now())}, {"kind", kind}, {"ref", ref}};
    if (!detail.isEmpty())
        e["detail"] = detail;
    m_events.append(e);
    while (m_events.size() > kMaxEvents)
        m_events.removeFirst();
}

void Hub::save() const {
    QJsonArray list;
    for (const Device& d : m_devices)
        list.append(d.storedJson());
    if (!writeSecretFile(QDir(m_stateDir).filePath("devices.json"), {{"devices", list}}))
        qWarning("morfIoT: impossible d'ecrire le registre des equipements");
}

QJsonObject Hub::metrics() const {
    int reachable = 0;
    for (const Device& d : m_devices)
        reachable += d.reachable ? 1 : 0;
    return {{"devices", m_devices.size()}, {"reachable", reachable}};
}

} // namespace morfiot
