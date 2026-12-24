// Regles du modele commun : references, bornes des commandes, garde des hotes.
#include "morfiot/Device.h"
#include <QJsonDocument>
#include "morfiot/OriginCheck.h"
#include <cstdio>

#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main() {
    using namespace morfiot;
    CHECK(slug(QString::fromUtf8("Chambre d'été")) == "chambre-d-ete");
    CHECK(uniqueRef("Salon", "Lampe", {}) == "salon.lampe");
    CHECK(uniqueRef("Salon", "Lampe", {"salon.lampe"}) == "salon.lampe-2");
    CHECK(uniqueRef("", "", {}) == "appareil");
    CHECK(!isValidRef("Salon Lampe") && !isValidRef("../x") && isValidRef("salon.lampe-2"));

    Device d;
    d.capabilities = {"switch", "brightness", "thermostat", "color", "sensor"};
    CHECK(!d.publicJson().contains("address"));
    d.params = {{"ip", "192.0.2.7"}, {"local_key", "secret"}};
    CHECK(d.publicJson().value("address") == "192.0.2.7" && !d.publicJson().contains("params"));
    CHECK(checkCommand(d, "switch", true).isEmpty());
    CHECK(checkCommand(d, "switch", "on") == "out_of_range");
    CHECK(checkCommand(d, "brightness", 0) == "out_of_range");
    CHECK(checkCommand(d, "brightness", 100).isEmpty());
    CHECK(checkCommand(d, "color_temperature", 3000) == "unsupported_capability");
    CHECK(checkCommand(d, "sensor", 1) == "unsupported_capability");
    CHECK(checkCommand(d, "thermostat", 30) == "out_of_range");   // borne de securite
    CHECK(checkCommand(d, "thermostat", QJsonValue()).isEmpty()); // retour au programme
    CHECK(checkCommand(d, "color", QJsonObject{{"h", 10}}) == "out_of_range");

    d.params = {{"local_key", "secret"}};
    CHECK(!QString::fromUtf8(QJsonDocument(d.publicJson()).toJson()).contains("secret"));

    CHECK(isLocalHostHeader("192.168.1.5:8796") && isLocalHostHeader("monserveur:8796"));
    CHECK(isLocalHostHeader("monserveur.local") && !isLocalHostHeader("evil.example.com:8796"));
    std::printf("model: OK\n");
    return 0;
}
