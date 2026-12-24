# morfIoT

*Lire dans une autre langue : [English](README.md) · **Français** (ce document).*

[![Version](https://img.shields.io/badge/version-0.1.0-blue)](CHANGELOG.md)
![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus)
![Qt](https://img.shields.io/badge/Qt-6-41CD52?logo=qt)
![Build](https://img.shields.io/badge/CMake-3.21+-064F8C?logo=cmake)
![License](https://img.shields.io/badge/License-GPL--3.0--only-blue)

**morfIoT communique avec les objets connectés de la maison, quel que soit leur fabricant.**

J'avais commencé à piloter ma bande LED depuis LanAtlas, qui n'était pas fait pour ça : une
application qui cartographie le réseau n'a pas à connaître le protocole d'une ampoule. morfIoT
reprend cette charge, et les autres composants du parc lui parlent d'équipements, de pièces et de
capacités, sans savoir qui les a fabriqués.

Il communique, il n'automatise pas : ni scénarios, ni plannings, ni règles.

## Ce qui est géré

| Intégration | Portée | Éprouvé sur du matériel |
|---|---|---|
| Tuya (LAN, protocole 3.5) | lampes, bandes LED, prises | protocole repris de LanAtlas ; cette version, non |
| Philips Hue (API locale v2) | lampes du pont | non |
| Tado V3 (cloud) | thermostats par zone | non |

Matter et les Tado X ne sont pas gérés. Chaque intégration est testée contre un faux appareil :
cela prouve la logique, pas le comportement d'un firmware réel.

## Compiler

Qt 6 (Core, Gui, Network). morfBeacon est vendoré dans `third_party/morf/beacon`.

```sh
cmake --preset mingw        # ou linux / linux-arm64
cmake --build --preset mingw
ctest --test-dir build-mingw
```

## Installer et configurer

```sh
sudo ./service.py install
```

Ouvrir ensuite `http://<machine>:8796/`, onglet **Intégrations** :

- **Tuya** : importer les « local keys » (`devices.json` de tinytuya, ou les lignes `keys\...=...`
  du `settings.ini` de LanAtlas), puis **Découvrir**.
- **Hue** : presser le bouton du pont, saisir son adresse, **Appairer**.
- **Tado** : **Relier le compte**, autoriser sur la page de Tado, confirmer.

## Limites

- Réseau local de confiance, sans authentification, comme le reste du parc : toute machine du
  réseau peut commander. L'accès extérieur passe par le VPN.
- Les consignes de chauffage sont bornées de 5 à 25 °C.
- Tado limite les requêtes : les zones sont relues toutes les 30 minutes.

## Documentation

- [Contrat d'API `morfiot/1`](docs/fr/API.md)
- [Architecture](docs/fr/ARCHITECTURE.md)
- [Emplacements des fichiers](docs/fr/FILESYSTEM.md)

## Licence

GPL-3.0-only - © 2026 morfredus.
