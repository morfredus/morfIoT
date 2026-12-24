# Architecture

```
consommateurs (morfDesktop, LanAtlas, page d'admin)
        |  API morfiot/1
   HttpServer
        |
       Hub  ── registre, persistance, événements, validation des commandes
        |
   Integration (une par protocole, chacune dans son fil)
     TuyaIntegration · HueIntegration · TadoIntegration
```

## Fils d'exécution

Le Hub et le serveur HTTP vivent dans le fil principal. Chaque intégration a son fil et y
exécute ses appels **bloquants**, l'un après l'autre. Un fabricant lent ne fige ni l'API ni les
autres ; à l'intérieur d'une intégration, un appareil injoignable retarde les suivants
(quelques secondes au plus).

## Ajouter une intégration

1. Dériver `morfiot::Integration` (`include/morfiot/Integration.h`) : `setup`, `status`,
   `discover`, `read`, `execute`.
2. Convertir vers les unités du modèle commun (`include/morfiot/Device.h`).
3. L'ajouter dans `src/Service.cpp` et dans la liste des sources CMake.
4. Écrire son faux serveur dans `test/integrations-test.cpp`.

Les intégrations existantes ne changent pas.

## Ce qui est stocké

Dans le dossier d'état (`/var/lib/morfsystem/morfiot`), en écriture atomique et lisible par le
seul service : `devices.json` (registre), `tuya.json`, `hue.json`, `tado.json`, `xsense*.json` (secrets), et
`http.port` (dernier port obtenu). L'historique des mesures n'est pas du ressort de morfIoT.
