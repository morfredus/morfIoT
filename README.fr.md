# morfIoT

*Lire dans une autre langue : [English](README.md) · **Français** (ce document).*

[![Version](https://img.shields.io/badge/version-0.6.0-blue)](CHANGELOG.md)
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
| Tuya (LAN, protocole 3.5) | lampes, bandes LED, prises, ambiances et animations | lampe blanche ; bande adressable et couleur, non |
| Philips Hue (API locale v2) | lampes du pont, scènes et effets | lampe couleur |
| tado V3 et X (cloud) | thermostats par zone ou pièce | tado X : découverte |
| X-Sense (local via la base SBS50, cloud en complément) | capteurs, lecture seule | STH51, XS01-M, SWS0A |
| Caméras X-Sense (cloud seulement) | dernière vignette et mouvements, sans direct | à batterie et panneau solaire |

Matter n'est pas géré. Chaque intégration est testée contre un faux appareil :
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
- **X-Sense, en local** (base SBS50) : dans l'application X-Sense, réglages de la base, « Connect to
  Home Assistant », saisir l'adresse IP, le port, l'utilisateur et le mot de passe affichés par la
  carte X-Sense. Puis **Découvrir**. Aucun compte n'est nécessaire pour ce que la base publie. La base retient
  l'adresse saisie : la réserver pour l'hôte dans la box. Si elle change quand même, la base est
  perdue jusqu'à la nouvelle saisie, et le cloud (compte relié) continue de donner les mesures.
- **X-Sense, par le cloud** (le reste) : adresse et mot de passe du compte, **Relier le compte**, puis **Découvrir**. Le mot
  de passe n'est pas enregistré. Préférer un compte dédié avec lequel la maison est partagée.

## Caméras

Après **Relier le compte** X-Sense, **Découvrir** propose aussi les caméras (un compte relié avant
la 0.5.0 doit l'être de nouveau). Chaque fiche montre la
dernière image enregistrée par X-Sense, l'heure du dernier mouvement, le nombre sur 24 heures et la
pile. Tout vient du cloud X-Sense : aucun flux local n'existe, et il n'y a pas de direct. Ces
lectures ne réveillent pas la caméra. L'adresse de l'image est temporaire et signée ; elle est lue
directement par le navigateur.

## Alertes

Quand un morfNotify est présent sur le réseau, morfIoT lui signale, pour les capteurs seulement :
alarme (fumée, eau) et fin d'alarme, pile faible, défaut, fin de vie, et capteur muet depuis 30
minutes. Chaque fait est signalé une fois, avec les destinations par défaut de morfNotify. Sans
morfNotify rien ne bloque : l'alerte part dès qu'il répond. `"alerts": {"enabled": false}` les
coupe. Les alertes propres à l'application X-Sense restent à conserver.

## Limites

- Réseau local de confiance, sans authentification, comme le reste du parc : toute machine du
  réseau peut commander. L'accès extérieur passe par le VPN.
- Les consignes de chauffage sont bornées de 5 à 25 °C.
- Tado limite les requêtes : les zones sont relues toutes les 30 minutes.
- X-Sense en local : MQTT sans chiffrement, imposé par la base, sur le port 1883. La base répète
  ses états toutes les 15 minutes ; un capteur muet est déclaré absent après 35 minutes. Les
  appareils Wi-Fi sans base ne passent pas par là. L'appairage des capteurs
  reste dans l'application X-Sense.
- Le cloud X-Sense est facultatif et relu à part : son indisponibilité ne retarde pas le local.
- Le cloud X-Sense n'a pas d'interface officielle : l'intégration suit le projet libre
  [python-xsense](https://github.com/theosnel/python-xsense) et peut cesser de fonctionner sans
  préavis. Les valeurs sont relues chaque minute, ce n'est pas un dispositif d'alerte. Les caméras
  ne sont pas gérées.
- La page est servie en HTTP : un mot de passe saisi traverse le réseau local en clair.

## Documentation

- [Contrat d'API `morfiot/1`](docs/fr/API.md)
- [Architecture](docs/fr/ARCHITECTURE.md)
- [Emplacements des fichiers](docs/fr/FILESYSTEM.md)

## Licence

GPL-3.0-only - © 2026 morfredus.
