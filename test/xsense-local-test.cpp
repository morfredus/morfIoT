// Voie locale X-Sense : un faux poste SBS50 parle MQTT sur la boucle locale, et
// le "cloud" est un serveur muet. La lecture doit rester immediate.
#include "xsense/XSenseLocal.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); std::fflush(stdout); return 1; } } while (0)

using namespace morfiot;

static QByteArray str(const QByteArray& s) {
    return QByteArray(1, char(s.size() >> 8)) + char(s.size() & 0xff) + s;
}
static QByteArray packet(quint8 header, const QByteArray& body) {
    QByteArray out(1, char(header));
    int n = body.size();
    do { out += char((n % 128) | (n > 127 ? 0x80 : 0)); n /= 128; } while (n);
    return out + body;
}
static QByteArray connectPacket(const QByteArray& password) {
    return packet(0x10, str("MQTT") + '\4' + char(0xC6) + QByteArray("\0\x3c", 2) + str("sbs")
                  + str("xsense/sbs50/SBS50AB12/availability") + str("offline")
                  + str("xsense") + str(password));
}
static QByteArray exchange(QTcpSocket& s, const QByteArray& out) {
    s.write(out);
    QElapsedTimer t; t.start();
    while (t.elapsed() < 3000 && s.bytesAvailable() < 2 && s.state() != QAbstractSocket::UnconnectedState)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return s.readAll();
}
static void spin(int ms) {
    QElapsedTimer t; t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    QTcpServer mute;   // accepte la connexion et ne repond jamais
    CHECK(mute.listen(QHostAddress::LocalHost));
    QTemporaryDir dir;
    auto* cloud = new XSenseIntegration(dir.filePath("xsense.json"),
        QStringLiteral("http://127.0.0.1:%1").arg(mute.serverPort()));
    XSenseLocal x(cloud, true, dir.path(), 0);
    x.start();
    CHECK(x.mqttPort() != 0);
    const QByteArray password =
        x.status().data.value("mqtt").toObject().value("password").toString().toLatin1();
    CHECK(password.size() == 16);

    QTcpSocket intruder;
    intruder.connectToHost(QHostAddress::LocalHost, x.mqttPort());
    CHECK(intruder.waitForConnected(2000));
    CHECK(exchange(intruder, connectPacket("faux")) == QByteArray("\x20\x02\x00\x04", 4));

    QTcpSocket base;
    base.connectToHost(QHostAddress::LocalHost, x.mqttPort());
    CHECK(base.waitForConnected(2000));
    CHECK(exchange(base, connectPacket(password)) == QByteArray("\x20\x02\x00\x00", 4));
    CHECK(exchange(base, packet(0x82, QByteArray("\0\1", 2) + str("xsense/sbs50/SBS50AB12/device/1/cmd") + '\1'))
          == QByteArray("\x90\x03\x00\x01\x01", 5));

    const QByteArray node = "SBS50AB12_00000003";
    auto publish = [&](const QByteArray& entity, const QByteArray& kind, const QByteArray& payload) {
        const QByteArray topic = "homeassistant/binary_sensor/" + node + '/' + node + '_' + entity + '/' + kind;
        base.write(packet(0x30, str(topic) + payload));
    };
    publish("smokealarm", "config", R"({"device_class":"smoke","payload_on":"Detected",)"
            R"("value_template":"{{ value_json.status }}","device":{"model":"XS01-M"}})");
    publish("smokealarm", "state", "{\n\t\"status\":\t\"Detected\"\n}");
    publish("battery", "state", R"({"status":"Normal"})");
    publish("online", "state", R"({"status":"Online"})");
    spin(300);

    QString error;
    Device d;
    d.id = "d1";
    d.nativeId = "00000003";
    d.params = {{"station_sn", "AB12"}, {"station_type", "SBS50"}};
    QElapsedTimer quick;
    quick.start();
    Reading r = x.read({d}).value("d1");
    CHECK(quick.elapsed() < 500);          // le cloud muet n'est pas attendu
    CHECK(r.ok);
    CHECK(r.state.value("alarm").toBool());
    CHECK(!r.state.value("battery_low").toBool());

    publish("smokealarm", "state", R"({"status":"Cleared"})");
    spin(200);
    r = x.read({d}).value("d1");
    CHECK(r.ok && !r.state.value("alarm").toBool());

    // Format groupe des thermometres et detecteurs d'eau (messages releves sur
    // une SBS50 reelle) : la config indique le sujet et la cle.
    auto grouped = [&](const QByteArray& id, const QByteArray& entity, const QByteArray& config) {
        const QByteArray n = "SBS50AB12_" + id;
        base.write(packet(0x30, str("homeassistant/sensor/" + n + '/' + n + '_' + entity + "/config")
            + R"({"state_topic":"xsense/sbs50/)" + n + R"(/state",)" + config + '}'));
    };
    auto state = [&](const QByteArray& id, const QByteArray& json) {
        base.write(packet(0x30, str("xsense/sbs50/SBS50AB12_" + id + "/state") + json));
    };
    state("00000001", R"({"online":true,"temperature":17.3,"humidity":60.8,"batteryLow":true,)"
                      R"("temperatureMax":35,"alarmEnabled":true})");
    grouped("00000001", "temperature", R"("device_class":"temperature","value_template":"{{ value_json.temperature }}")");
    grouped("00000001", "temp_max", R"("device_class":"temperature","value_template":"{{ value_json.temperatureMax }}")");
    grouped("00000001", "temp_alarm", R"("value_template":"{{ 'ON' if value_json.alarmEnabled else 'OFF' }}")");
    grouped("00000001", "battery_low", R"("device_class":"battery","payload_on":"ON","value_template":"{{ 'ON' if value_json.batteryLow else 'OFF' }}")");
    grouped("00000006", "water_leak", R"("device_class":"moisture","payload_on":"ON","value_template":"{{ 'ON' if value_json.waterLeak else 'OFF' }}")");
    state("00000006", R"({"online":true,"waterLeak":true})");
    state("00000007", R"({"online":false})");
    spin(300);
    Device t = d, w = d, off = d;
    t.id = "t";   t.nativeId = "00000001";
    w.id = "w";   w.nativeId = "00000006";
    off.id = "o"; off.nativeId = "00000007";
    const auto all = x.read({t, w, off});
    CHECK(all.value("t").state.value("temperature").toDouble() == 17.3);
    CHECK(all.value("t").state.value("battery_low").toBool());
    CHECK(!all.value("t").state.contains("alarm"));
    CHECK(all.value("w").state.value("alarm").toBool());
    CHECK(!all.value("o").ok && all.value("o").error.startsWith("capteur hors ligne"));

    base.abort();                          // coupure : testament "offline"
    spin(300);
    r = x.read({d}).value("d1");
    CHECK(!r.ok && r.error.startsWith("base hors ligne"));
    // Depart sans testament (la base ne previent pas) : les valeurs gardees en
    // memoire ne comptent plus, pour que le cloud reprenne la main.
    QTcpSocket back;
    back.connectToHost(QHostAddress::LocalHost, x.mqttPort());
    CHECK(back.waitForConnected(2000));
    CHECK(exchange(back, connectPacket(password)) == QByteArray("\x20\x02\x00\x00", 4));
    back.write(packet(0x30, str("xsense/sbs50/SBS50AB12/availability") + "online"));
    spin(200);
    CHECK(x.read({d}).value("d1").ok);
    back.write(packet(0xE0, {}));
    spin(300);
    r = x.read({d}).value("d1");
    CHECK(!r.ok && r.error.startsWith("base deconnectee"));
    std::printf("xsense local: OK\n");
    return 0;
}
