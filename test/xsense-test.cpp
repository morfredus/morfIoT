// X-Sense : calculs contre des valeurs de reference, puis l'integration contre un
// faux service sur la boucle locale. Aucun compte, aucun acces reseau.
#include "morfiot/SecretFile.h"
#include "xsense/XSenseCrypto.h"
#include "xsense/XSenseIntegration.h"
#include "FakeHttp.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); std::fflush(stdout); return 1; } } while (0)

using namespace morfiot;

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    // --- SRP : valeurs calculees separement (entiers natifs de Python) --------
    QByteArray a;
    for (int i = 1; i <= 128; ++i)
        a += char(i);
    const xsense::Srp srp(a);
    CHECK(srp.publicA().startsWith("ce00119aff3d209146734fd8a5754ea0"));
    CHECK(srp.signature("abcdEF", "user-1", "p@ss w0rd", "8abc0123456789",
                        "e6d515d0394c7469ad4ae834fd5c3f284f3e6e9fcfb7e219a266d4f3614a053e70fe377468dd41ee"
                        "21e4a4f8afd918d2c218bea2eecea589dbf2a41699bbdc096b37cd850dc7a1296481b7ec6be1a82a"
                        "733b3a6c7f0325fd9646196b7b82224e5f160bcdcb2dd142fcaa579e6824e5ad40fbcfdda97712a4"
                        "b24392406a47fae13b7ce85a62ac072736260834b6c1da9f03550cdb5223cfd373161727edb0c5e9"
                        "095c4b09520714577e6e3967c32c97078df448e51e7e1d6651607cf8f6034a6db3c1222258762ec2"
                        "6bf3224fe85963f3855b10a89c7820ee22d0d0acd298e623b407414cef7961cef0dc8a730288722c"
                        "6d28a067e685c1d7c3b77071f01835e4daf01131bdbd11cdbb6018d85c841953da638ed82fedee4b"
                        "af4de0b640f1e9c21823ffb60a3f57059522328ce2e9a1429d106168bf94e36625c4f2b1587f1140"
                        "ac7b615481459d2600ffff6758ad7a8134f0c4b551517697aaf090ace6fbf80fcbfbbf7aef0270b0"
                        "deb6f133c1dd413a015631fccc86fc0b2fd6e3153c39d8b8", "block", "Thu Dec 3 09:05:07 UTC 2026")
          == "BXA2Cw7t9L4lt48sg+z6366BAvjxVF/4Hc5rUlDF0p0=");
    CHECK(xsense::cognitoTimestamp(QDateTime::fromString("2026-12-03T09:05:07Z", Qt::ISODate))
          == "Thu Dec 3 09:05:07 UTC 2026");

    // --- SigV4 -----------------------------------------------------------------
    const QByteArray auth = xsense::sigV4Get("/things/SBS50ABC/shadow", "name=2nd_mainpage",
        {{"content-type", "application/x-amz-json-1.0"}, {"host", "eu-central-1.x-sense-iot.com"},
         {"user-agent", "ua"}, {"x-amz-date", "20261224T101500Z"}, {"x-amz-security-token", "tok"}},
        "AKID", "secretKEY", "eu-central-1", "20261224T101500Z");
    CHECK(auth.endsWith("Signature=68a8c512305afce51684525a0bcb2a9a549600af53134f47351fa028d236f63e"));

    // --- Integration ------------------------------------------------------------
    FakeHttp cloud;
    CHECK(cloud.listen(QHostAddress::LocalHost));
    // "XXXX" + secret + "X", en base64, comme le service.
    const QByteArray secret = QByteArray("XXXXsecretX").toBase64();
    cloud.routes["POST /app"] = R"({"reCode":200,"reData":{"clientId":"cid","clientSecret":")" + secret
                                + R"(","cgtRegion":"r","userPoolId":"r_abcdEF"}})";
    cloud.routes["POST /"] = R"({"ChallengeParameters":{"USERNAME":"u1","USER_ID_FOR_SRP":"u1",)"
        R"("SALT":"8abc","SRP_B":"1234","SECRET_BLOCK":"YmxvY2s="},)"
        R"("AuthenticationResult":{"AccessToken":"at","RefreshToken":"rt-secret","ExpiresIn":3600}})";

    QTemporaryDir dir;
    XSenseIntegration x(dir.filePath("xsense.json"), cloud.base(), cloud.base(), cloud.base());
    CHECK(!x.setup({{"email", "a@b.c"}}).ok);
    CHECK(x.setup({{"email", "a@b.c"}, {"password", "motdepasse"}}).ok);
    CHECK(x.status().data.value("configured").toBool());
    CHECK(!x.status().data.value("relink").toBool());
    CHECK(cloud.seen.join('\n').contains("\"appCode\":\"1400\""));
    // Compte relie par une version precedente : capteurs gardes, cameras a relier.
    writeSecretFile(dir.filePath("old.json"),
                    {{"email", "a@b.c"}, {"user_id", "u1"}, {"refresh_token", "rt"}});
    XSenseIntegration old(dir.filePath("old.json"), cloud.base(), cloud.base(), cloud.base());
    CHECK(old.status().data.value("relink").toBool());
    CHECK(cloud.seen.join('\n').contains("PASSWORD_CLAIM_SIGNATURE"));
    CHECK(!cloud.seen.join('\n').contains("motdepasse"));
    const QByteArray stored = QJsonDocument(readJsonFile(dir.filePath("xsense.json"))).toJson();
    CHECK(stored.contains("rt-secret") && !stored.contains("motdepasse"));

    // Le faux service repond la meme chose a toutes les requetes "/app".
    cloud.routes["POST /app"] = R"({"reCode":200,"reData":{"accessKeyId":"k","secretAccessKey":"s",)"
                                R"("sessionToken":"t"}})";
    cloud.routes["GET /things/SBS50AB12/shadow?name=2nd_mainpage"] =
        R"({"state":{"reported":{"devs":{"S1":{"online":"1","status":{"alarmStatus":"1","batInfo":"3"}},)"
        R"("T1":{"a":"0","b":"19.5","c":"48","online":"1"},"O1":{"online":"0"}}}}})";
    auto sensor = [](const QString& id, const QString& type) {
        Device d;
        d.id = d.nativeId = id;
        d.params = {{"region", "r"}, {"station_sn", "AB12"}, {"station_type", "SBS50"},
                    {"device_type", type}};
        return d;
    };
    const auto read = x.read({sensor("S1", "XS0B-MR"), sensor("T1", "STH51"), sensor("O1", "SWS51")});
    CHECK(read.value("S1").ok && read.value("S1").state.value("alarm").toBool());
    CHECK(read.value("S1").state.value("battery_level").toInt() == 3);
    CHECK(read.value("T1").state.value("temperature").toDouble() == 19.5);
    CHECK(read.value("T1").state.value("humidity").toDouble() == 48);
    CHECK(!read.value("T1").state.value("alarm").toBool());
    CHECK(!read.value("O1").ok);
    CHECK(cloud.seen.join('\n').count("GET /things/") == 1);   // un appel par station
    // --- Cameras : jeton video, liste, derniers mouvements -----------------------
    x.setCameraEndpoints(cloud.base(), cloud.base());
    cloud.routes["POST /ipc"] = R"({"reCode":200,"reData":{"token":"vt","countryNo":"33","language":"fr"}})";
    cloud.routes["POST /device/listuserdevices"] = R"({"result":0,"data":{"list":[{"serialNumber":"CAM1",)"
        R"("deviceName":"Jardin","online":1,"batteryLevel":15,"thumbImgUrl":"https://img/old","thumbImgTime":100}]}})";
    cloud.routes["POST /library/newselectlibrary/event"] = R"({"result":0,"data":{"list":[)"
        R"({"serialNumber":"CAM1","timestamp":2000,"tags":"person","imageUrl":"https://img/new"},)"
        R"({"serialNumber":"CAM1","timestamp":1500,"imageUrl":"https://img/mid"},)"
        R"({"serialNumber":"AUTRE","timestamp":9000,"imageUrl":"https://img/autre"}]}})";
    Device cam;
    cam.id = "c";
    cam.nativeId = "CAM1";
    cam.params = {{"camera", true}, {"node", "EU"}};
    cloud.routes["POST /device/devicePushImage"] = R"({"result":0,"data":{"list":[)"
        R"({"serialNumber":"CAM1","lastPushImageUrl":"https://img/push","lastPushTime":3000}]}})";
    cloud.seen.clear();
    const Reading seen = x.read({cam}).value("c");
    CHECK(seen.ok);
    CHECK(seen.state.value("image").toString() == "https://img/push");
    CHECK(seen.state.value("image_time").toInt() == 3000);
    CHECK(seen.state.value("event_image").toString() == "https://img/new");
    CHECK(seen.state.value("event_image_time").toInt() == 2000);
    CHECK(checkCommand(cam, "refresh", true).isEmpty());
    CHECK(seen.state.value("motion").toString() == "person");
    CHECK(seen.state.value("motion_time").toInt() == 2000);
    CHECK(seen.state.value("motion_count").toInt() == 2);
    CHECK(seen.state.value("battery_low").toBool());
    CHECK(cloud.seen.join('\n').contains("\"bizCode\":\"C10101\""));
    CHECK(cloud.seen.join('\n').count("POST /ipc") == 1);
    cloud.routes["POST /device/getWebrtcTicket"] =
        R"({"result":0,"data":{"signalServer":"signal.example","id":"v1","sign":"s","accessToken":"secret"}})";
    const Result ticket = x.execute(cam, "live", {});
    CHECK(ticket.ok && ticket.data.value("serialNumber").toString() == "CAM1");
    CHECK(ticket.data.value("signalServer").toString() == "signal.example");
    CHECK(!ticket.data.contains("accessToken"));
    CHECK(!x.execute(cam, "switch", true).ok);
    cloud.routes["POST /device/listuserdevices"] = R"({"result":0,"data":{"list":[{"serialNumber":"CAM1","online":0}]}})";
    CHECK(!x.read({cam}).value("c").ok);
    std::printf("xsense: OK\n");
    return 0;
}
