// Les trois integrations et l'API HTTP, contre de faux appareils sur la boucle
// locale : aucun materiel, aucun acces reseau, aucune alerte pare-feu.
#include "morfiot/Hub.h"
#include "morfiot/HttpServer.h"
#include "morfiot/SecretFile.h"
#include "crypto/AesGcm.h"
#include "hue/HueIntegration.h"
#include "tado/TadoIntegration.h"
#include "tuya/TuyaIntegration.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMessageAuthenticationCode>
#include <QNetworkAccessManager>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtEndian>
#include <cstdio>

#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); std::fflush(stdout); return 1; } } while (0)

using namespace morfiot;

namespace {

const QByteArray kKey = "0123456789abcdef";

// Fausse bande LED Tuya 3.5 : memes trames, meme negociation de session.
class FakeTuya : public QTcpServer {
public:
    QJsonObject dps{{"20", false}, {"21", "white"}, {"22", 500}, {"23", 0}, {"24", "000003e803e8"}};

    FakeTuya() {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket* s = nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [this, s]() { drain(s); });
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        });
    }

private:
    static QByteArray hmac(const QByteArray& key, const QByteArray& m) {
        return QMessageAuthenticationCode::hash(m, key, QCryptographicHash::Sha256);
    }
    static void be32(QByteArray& b, quint32 v) {
        char x[4];
        qToBigEndian(v, x);
        b.append(x, 4);
    }
    void reply(QTcpSocket* s, quint32 cmd, const QByteArray& plain, const QByteArray& key) {
        QByteArray frame;
        be32(frame, 0x6699);
        frame.append(2, '\0');
        be32(frame, 1);
        be32(frame, cmd);
        be32(frame, quint32(plain.size() + 28));
        const QByteArray iv(12, 'i');
        frame += iv + AesGcm::encrypt(key, iv, frame.mid(4), plain);
        be32(frame, 0x9966);
        s->write(frame);
    }
    void drain(QTcpSocket* s) {
        QByteArray buf = s->property("buf").toByteArray() + s->readAll();
        while (buf.size() >= 18) {
            const auto* p = reinterpret_cast<const uchar*>(buf.constData());
            const quint32 cmd = qFromBigEndian<quint32>(p + 10), len = qFromBigEndian<quint32>(p + 14);
            if (quint32(buf.size()) < 18 + len + 4)
                break;
            const QByteArray session = s->property("session").toByteArray();
            const QByteArray key = cmd < 6 ? kKey : session;
            const QByteArray body = buf.mid(18, int(len));
            const QByteArray plain = AesGcm::decrypt(key, body.left(12), buf.mid(4, 14),
                                                     body.mid(12, body.size() - 28), body.right(16));
            buf.remove(0, int(18 + len + 4));
            const QByteArray remote(16, 'r');
            if (cmd == 3) {
                s->setProperty("local", plain);
                reply(s, 4, remote + hmac(kKey, plain), kKey);
            } else if (cmd == 5) {
                const QByteArray local = s->property("local").toByteArray();
                QByteArray x(16, 0);
                for (int i = 0; i < 16; ++i)
                    x[i] = char(local[i] ^ remote[i]);
                s->setProperty("session",
                               AesGcm::encrypt(kKey, local.left(12), {}, x).left(16));
            } else if (cmd == 0x10) {
                reply(s, 0x10, QJsonDocument(QJsonObject{{"dps", dps}}).toJson(QJsonDocument::Compact),
                      session);
            } else if (cmd == 0x0d) {
                const QJsonObject set = QJsonDocument::fromJson(plain.mid(15)).object()
                                            .value("data").toObject().value("dps").toObject();
                for (auto it = set.constBegin(); it != set.constEnd(); ++it)
                    dps[it.key()] = it.value();
                reply(s, 0x0d, "{}", session);
            }
        }
        s->setProperty("buf", buf);
    }
};

// Faux serveur HTTP pour le pont Hue et le cloud Tado : une reponse par route.
class FakeHttp : public QTcpServer {
public:
    QHash<QByteArray, QByteArray> routes;   // "METHODE /chemin" -> corps JSON
    QList<QByteArray> seen;                 // "METHODE /chemin corps"

    FakeHttp() {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket* s = nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [this, s]() {
                const QByteArray buf = s->property("buf").toByteArray() + s->readAll();
                s->setProperty("buf", buf);
                const int end = buf.indexOf("\r\n\r\n");
                const int at = buf.toLower().indexOf("content-length:");
                const int length = at < 0 ? 0 : buf.mid(at + 15, buf.indexOf("\r\n", at) - at - 15)
                                                    .trimmed().toInt();
                if (end < 0 || buf.size() < end + 4 + length)
                    return;
                const QList<QByteArray> line = buf.left(buf.indexOf("\r\n")).split(' ');
                const QByteArray route = line.value(0) + ' ' + line.value(1);
                seen << route + ' ' + buf.mid(end + 4);
                const QByteArray body = routes.value(route, "{}");
                s->write("HTTP/1.1 " + QByteArray(routes.contains(route) ? "200 OK" : "404 No")
                         + "\r\nContent-Type: application/json\r\nContent-Length: "
                         + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        });
    }
    QString base() const { return "http://127.0.0.1:" + QString::number(serverPort()); }
};

template <typename F> bool waitFor(F done, int ms = 8000) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > ms)
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    return true;
}

struct Answer { int status = 0; QJsonObject body; };

Answer http(const QString& method, const QString& url, const QJsonObject& body = {},
            const QByteArray& origin = {}) {
    static QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!origin.isEmpty())
        req.setRawHeader("Origin", origin);
    QNetworkReply* r = nam.sendCustomRequest(req, method.toLatin1(),
        body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson(QJsonDocument::Compact));
    waitFor([r]() { return r->isFinished(); });
    Answer a{r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
             QJsonDocument::fromJson(r->readAll()).object()};
    delete r;
    return a;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;

    FakeTuya strip;
    CHECK(strip.listen(QHostAddress::LocalHost));
    FakeHttp hue;
    CHECK(hue.listen(QHostAddress::LocalHost));
    hue.routes["POST /api"] = R"([{"success":{"username":"hue-secret"}}])";
    hue.routes["GET /clip/v2/resource/light"] =
        R"({"errors":[],"data":[{"id":"l1","metadata":{"name":"Plafond"},"on":{"on":true},)"
        R"("dimming":{"brightness":40},"color_temperature":{"mirek":370},"color":{"xy":{"x":0.64,"y":0.33}}}]})";
    hue.routes["PUT /clip/v2/resource/light/l1"] = R"({"errors":[],"data":[]})";
    FakeHttp tado;
    CHECK(tado.listen(QHostAddress::LocalHost));
    tado.routes["POST /auth/device_authorize"] =
        R"({"device_code":"dev","user_code":"ABCD","verification_uri_complete":"https://example/x"})";
    tado.routes["POST /auth/token"] =
        R"({"access_token":"at","refresh_token":"tado-secret","expires_in":600})";
    tado.routes["GET /api/me"] = R"({"homes":[{"id":7}]})";
    tado.routes["GET /api/homes/7/zones"] = R"([{"id":1,"name":"Salon","type":"HEATING"}])";
    tado.routes["GET /api/homes/7/zoneStates"] =
        R"({"zoneStates":{"1":{"setting":{"power":"ON","temperature":{"celsius":19}},)"
        R"("sensorDataPoints":{"insideTemperature":{"celsius":18.4},"humidity":{"percentage":55}}}}})";
    tado.routes["PUT /api/homes/7/zones/1/overlay"] = "{}";

    Hub hub(dir.path());
    hub.add(new TuyaIntegration(dir.filePath("tuya.json"), false));
    hub.add(new HueIntegration(dir.filePath("hue.json")));
    hub.add(new TadoIntegration(dir.filePath("tado.json"), tado.base() + "/auth", tado.base() + "/api"));
    hub.start();

    ServiceConfig config;
    config.httpPort = 9170;
    config.bindAddress = "127.0.0.1";
    HttpServer server(config, &hub, QString());
    CHECK(server.start());
    const QString url = "http://127.0.0.1:" + QString::number(server.port());

    // --- Tuya : cle importee au format LanAtlas, ajout, lecture, commandes ---
    CHECK(http("POST", url + "/api/v1/integrations/tuya/setup",
               {{"ini", "[tuya]\nkeys\\bf123=" + QString::fromLatin1(kKey)}}).status == 200);
    const QJsonObject add{{"integration", "tuya"}, {"native_id", "bf123"}, {"name", "Bande"},
                          {"room", "Salon"},
                          {"params", QJsonObject{{"ip", "127.0.0.1"}, {"port", strip.serverPort()}}}};
    CHECK(http("POST", url + "/api/v1/devices", add).body.value("ref").toString() == "salon.bande");
    CHECK(http("POST", url + "/api/v1/devices", add).status == 409);
    CHECK(waitFor([&]() { return hub.find("salon.bande")->reachable; }));
    CHECK(hub.find("salon.bande")->type == "light");
    CHECK(hub.find("salon.bande")->state.value("brightness").toInt() == 50);

    const QString cmd = url + "/api/v1/devices/salon.bande/commands";
    CHECK(http("POST", cmd, {{"capability", "switch"}, {"value", true}}).status == 200);
    CHECK(strip.dps.value("20").toBool());
    CHECK(http("POST", cmd, {{"capability", "brightness"}, {"value", 65}}).status == 200);
    CHECK(strip.dps.value("22").toInt() == 650);
    CHECK(http("POST", cmd, {{"capability", "color"}, {"value", QJsonObject{{"h", 120}, {"s", 100}}}}).status == 200);
    CHECK(strip.dps.value("21").toString() == "colour");
    CHECK(http("POST", cmd, {{"capability", "brightness"}, {"value", 101}}).status == 400);
    // Ecriture venue d'une page tierce : refusee, rien n'est envoye a l'appareil.
    CHECK(http("POST", cmd, {{"capability", "switch"}, {"value", false}}, "http://evil.test").status == 403);
    CHECK(strip.dps.value("20").toBool());

    // --- Hue -------------------------------------------------------------
    CHECK(http("POST", url + "/api/v1/integrations/hue/setup",
               {{"host", "127.0.0.1:" + QString::number(hue.serverPort())}, {"scheme", "http"}}).status == 200);
    const Answer lights = http("POST", url + "/api/v1/integrations/hue/discover");
    CHECK(lights.body.value("devices").toArray().first().toObject().value("name") == "Plafond");
    CHECK(http("POST", url + "/api/v1/devices",
               {{"integration", "hue"}, {"native_id", "l1"}, {"name", "Plafond"}, {"room", "Salon"}}).status == 200);
    CHECK(waitFor([&]() { return hub.find("salon.plafond")->reachable; }));
    CHECK(hub.find("salon.plafond")->state.value("color_temperature").toInt() == 2703);
    const int redHue = hub.find("salon.plafond")->state.value("color").toObject().value("h").toInt();
    CHECK(redHue < 15 || redHue > 345);
    CHECK(http("POST", url + "/api/v1/devices/salon.plafond/commands",
               {{"capability", "brightness"}, {"value", 80}}).status == 200);
    CHECK(hue.seen.join('\n').contains(R"({"dimming":{"brightness":80}})"));

    // --- Tado ------------------------------------------------------------
    const QString tadoSetup = url + "/api/v1/integrations/tado/setup";
    CHECK(http("POST", tadoSetup).body.value("code") == "ABCD");
    CHECK(http("POST", tadoSetup, {{"action", "poll"}}).status == 200);
    CHECK(http("POST", url + "/api/v1/integrations/tado/discover").body.value("devices").toArray().size() == 1);
    CHECK(http("POST", url + "/api/v1/devices",
               {{"integration", "tado"}, {"native_id", "1"}, {"name", "Chauffage"}, {"room", "Salon"},
                {"type", "thermostat"}, {"capabilities", QJsonArray{"thermostat", "sensor"}}}).status == 200);
    CHECK(waitFor([&]() { return hub.find("salon.chauffage")->reachable; }));
    CHECK(hub.find("salon.chauffage")->state.value("temperature").toDouble() == 18.4);
    CHECK(http("POST", url + "/api/v1/devices/salon.chauffage/commands",
               {{"capability", "thermostat"}, {"value", 20.5}}).status == 200);
    CHECK(tado.seen.join('\n').contains(R"("celsius":20.5)"));

    // --- Registre, secrets, page -----------------------------------------
    CHECK(http("GET", url + "/api/v1/devices?room=salon").body.value("devices").toArray().size() == 3);
    const QByteArray listing = QJsonDocument(http("GET", url + "/api/v1/devices").body).toJson();
    CHECK(!listing.contains(kKey) && !listing.contains("local_key"));
    CHECK(!QJsonDocument(http("GET", url + "/api/v1/integrations").body).toJson().contains("secret"));
    CHECK(http("PATCH", url + "/api/v1/devices/salon.bande", {{"name", "Ruban"}}).status == 200);
    CHECK(hub.find("salon.bande")->name == "Ruban");   // la reference ne bouge pas
    CHECK(!http("GET", url + "/api/v1/events").body.value("events").toArray().isEmpty());
    CHECK(http("GET", url + "/status").body.value("web_ui").toObject().value("port").toInt() == server.port());
    hub.stop();

    Hub reloaded(dir.path());
    reloaded.add(new TuyaIntegration(dir.filePath("tuya.json"), false));
    reloaded.start();
    CHECK(reloaded.find("salon.bande") != nullptr);
    CHECK(http("DELETE", url + "/api/v1/devices/salon.bande").status == 200);
    std::printf("integrations: OK\n");
    return 0;
}
