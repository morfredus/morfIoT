/*
 * morfIoT - demon de service
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Charge une configuration JSON, demarre les integrations, ouvre l'API HTTP et
 * annonce sa presence sur le LAN (morfBeacon). Le comportement propre au
 * service vit dans le Hub et les integrations.
 */

#include <QCoreApplication>
#include <QCommandLineParser>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QTextStream>

#include <morfiot/Service.h>
#include <morfiot/Paths.h>
#include <morfiot/Version.h>
#ifdef Q_OS_UNIX
#include <QSocketNotifier>
#include <csignal>
#include <sys/socket.h>
#include <unistd.h>
#endif

using morfiot::ServiceConfig;

namespace {

// Nom court du service (dossiers /etc, /var/lib, unite systemd). >>> A ADAPTER. <<<
const QString kServiceName = QStringLiteral("morfiot");

QTextStream& out() { static QTextStream s(stdout); return s; }
// err() est VIDE apres chaque ecriture : un QTextStream bufferise, et un demon systemd ne
// se termine jamais. Sans vidage explicite, avertissements et erreurs n'atteignent
// JAMAIS journalctl.
QTextStream& err() { static QTextStream s(stderr); return s; }

// Fusion recursive : les cles de `overlay` ecrasent celles de `base`. Deux objets
// se fusionnent en profondeur ; toute autre valeur (tableau, scalaire) remplace.
// Sert a superposer les surcharges editables (etat) sur la config admin (/etc).
void mergeInto(QJsonObject& base, const QJsonObject& overlay) {
    for (auto it = overlay.constBegin(); it != overlay.constEnd(); ++it) {
        const QJsonValue bv = base.value(it.key());
        if (bv.isObject() && it.value().isObject()) {
            QJsonObject merged = bv.toObject();
            mergeInto(merged, it.value().toObject());
            base[it.key()] = merged;
        } else {
            base[it.key()] = it.value();
        }
    }
}

QString findDefaultConfig() {
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir::current().filePath("morfiot.json"),
        QDir(exeDir).filePath("morfiot.json"),
        QDir(exeDir).filePath("config/morfiot.json"),
#ifdef Q_OS_UNIX
        QStringLiteral("/etc/morfsystem/morfiot/morfiot.json"),
        QStringLiteral("/etc/morfiot/morfiot.json"),   // ancien emplacement (avant le regroupement sous /etc/morfsystem)
#endif
    };
    for (const QString& c : candidates)
        if (QFileInfo::exists(c))
            return c;
    return {};
}

// Lit un fichier JSON en objet. `required` distingue une absence tolérée (les
// surcharges, optionnelles) d'une erreur dure (la config admin demandée).
bool readJsonObject(const QString& path, bool required, QJsonObject* out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (!required) { *out = QJsonObject(); return true; }
        *error = QStringLiteral("impossible d'ouvrir %1 : %2").arg(path, f.errorString());
        return false;
    }
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        *error = QStringLiteral("JSON invalide dans %1 : %2").arg(path, pe.errorString());
        return false;
    }
    *out = doc.object();
    return true;
}

#ifdef Q_OS_UNIX
// Pont signal -> boucle Qt (technique « self-pipe »). Un gestionnaire de signal ne peut appeler
// que du code async-signal-safe : il écrit donc un octet dans une paire de sockets, et un
// QSocketNotifier le lit côté boucle d'événements pour appeler quit(). Ainsi SIGTERM (arrêt
// systemd) et SIGINT (Ctrl+C) déclenchent aboutToQuit, donc l'arrêt propre du service, au lieu
// d'une mort brutale qui laisserait l'état et le serveur HTTP en plan.
int g_signalFd[2] = {-1, -1};

void onTerminationSignal(int) {
    const char byte = 1;
    const ssize_t ignored = ::write(g_signalFd[0], &byte, 1);   // seul appel permis ici
    (void)ignored;
}

void installSignalBridge(QCoreApplication& app) {
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_signalFd) != 0)
        return;   // pas de pont : le service garde le comportement par défaut du signal
    auto* notifier = new QSocketNotifier(g_signalFd[1], QSocketNotifier::Read, &app);
    QObject::connect(notifier, &QSocketNotifier::activated, &app, [notifier]() {
        notifier->setEnabled(false);   // un seul quit() suffit, même si le signal est répété
        char byte = 0;
        const ssize_t ignored = ::read(g_signalFd[1], &byte, 1);
        (void)ignored;
        QCoreApplication::quit();
    });
    struct sigaction action {};
    action.sa_handler = onTerminationSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    ::sigaction(SIGTERM, &action, nullptr);
    ::sigaction(SIGINT, &action, nullptr);
}
#endif

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("morfIoT"));
    QCoreApplication::setApplicationVersion(morfiot::version());

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("morfIoT - communication avec les objets connectes "
                       "(API morfiot/1 et page d'administration)."));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption configOpt({"c", "config"},
        QStringLiteral("Fichier de configuration JSON."), QStringLiteral("chemin"));
    parser.addOption(configOpt);
    parser.process(app);

    ServiceConfig config;
    QString configPath = parser.value(configOpt);
    if (configPath.isEmpty())
        configPath = findDefaultConfig();

    if (configPath.isEmpty()) {
        err() << "Aucune configuration trouvee : reglages par defaut.\n";
        err().flush();
    } else {
        QString error;
        QJsonObject base;
        if (!readJsonObject(configPath, /*required=*/true, &base, &error)) {
            err() << "Erreur de configuration : " << error << '\n';
            err().flush();
            return 2;
        }
        out() << "Configuration chargee : " << configPath << '\n';

        // SUPERPOSITION (doctrine FILESYSTEM.md) : la config admin de /etc reste la
        // reference en lecture seule ; les preferences modifiees a l'execution
        // (UI web) vivent dans l'etat et sont appliquees PAR-DESSUS. Absence de
        // surcharges = cas normal, pas une erreur.
        const QString overridePath = morfiot::Paths::overrideConfigFile(kServiceName);
        QJsonObject overrides;
        if (!readJsonObject(overridePath, /*required=*/false, &overrides, &error)) {
            err() << "Surcharges ignorees (" << overridePath << ") : " << error << '\n';
            err().flush();
        } else if (!overrides.isEmpty()) {
            mergeInto(base, overrides);
            out() << "Surcharges appliquees : " << overridePath << '\n';
        }
        config = ServiceConfig::fromJson(base);
    }

    morfiot::Service service(config);
    if (!service.start()) {
        err() << "Le serveur HTTP n'a pu ecouter sur aucun port.\n";
        err().flush();
        return 3;
    }

    out() << "morfIoT v" << morfiot::version() << " demarre : http://"
          << config.bindAddress << ':' << service.httpPort() << "/\n";
    out().flush();

    // Arret propre (SIGTERM/SIGINT -> quit) : stop() du service ferme le serveur HTTP et
    // laisse les modules persister leur etat avant la sortie.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &service, [&service]() { service.stop(); });
#ifdef Q_OS_UNIX
    installSignalBridge(app);
#endif

    return app.exec();
}
