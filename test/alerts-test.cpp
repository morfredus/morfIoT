// Alertes : faux morfNotify sur la boucle locale, registre simule.
#include "Alerts.h"
#include "FakeHttp.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    FakeHttp notify;
    CHECK(notify.listen(QHostAddress::LocalHost));
    notify.routes.insert("POST /notify", R"({"accepted":true})");
    QTemporaryDir dir;

    auto device = [](const char* ref, bool reachable, QJsonObject state) {
        return QJsonObject{{"ref", ref}, {"name", ref}, {"room", "Chai"}, {"reachable", reachable},
                           {"capabilities", QJsonArray{"sensor"}}, {"state", state}};
    };
    QJsonArray now{device("eau", true, {{"alarm", false}}), device("fumee", false, {}),
                   QJsonObject{{"ref", "lampe"}, {"reachable", false},
                               {"capabilities", QJsonArray{"switch"}}}};
    auto source = [&]() { return now; };
    morfiot::Alerts alerts(source, dir.filePath("alerts.json"), notify.base());

    auto spin = [](int ms) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < ms)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    auto run = [&](qint64 at) { alerts.check(at); spin(300); return notify.seen.size(); };

    CHECK(run(1000) == 0);                       // tout va bien, muet depuis trop peu
    now[0] = device("eau", true, {{"alarm", true}});
    CHECK(run(1010) == 1);
    CHECK(notify.seen.last().contains("ALARME") && notify.seen.last().contains("\"error\""));
    CHECK(run(1020) == 1);                       // pas de repetition
    now[0] = device("eau", false, {{"alarm", true}});
    CHECK(run(1030) == 1);                       // injoignable : pas de fausse fin d'alarme
    now[0] = device("eau", true, {{"alarm", false}, {"battery_level", 1}});
    CHECK(run(1040) == 2);
    CHECK(notify.seen.last().contains("fin d'alarme") && notify.seen.last().contains("pile faible"));
    CHECK(run(1000 + morfiot::Alerts::kSilence) == 3);
    CHECK(notify.seen.last().contains("fumee") && !notify.seen.last().contains("lampe"));

    // Redemarrage : ce qui a ete signale le reste.
    morfiot::Alerts again(source, dir.filePath("alerts.json"), notify.base());
    again.check(9000);
    spin(300);
    CHECK(notify.seen.size() == 3);

    // morfNotify refuse : l'alerte est renvoyee ensuite.
    notify.routes.clear();
    now[0] = device("eau", true, {{"alarm", true}});
    CHECK(run(5000) == 4);
    notify.routes.insert("POST /notify", "{}");
    CHECK(run(5010) == 5);
    CHECK(run(5020) == 5);
    std::printf("alerts: OK\n");
    return 0;
}
