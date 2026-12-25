# À faire

## Matter

morfIoT comme contrôleur Matter. À étudier d'abord : la pile à employer (rien n'existe en Qt), son
poids sur un Raspberry Pi et l'appairage.

## Doublons d'appareils

Une fois Matter en place, un même appareil pourra arriver deux fois : par Matter et par son
intégration propriétaire (tado, Tuya, Hue, X-Sense).

- Un équipement unique, avec plusieurs chemins d'accès, et non deux cartes.
- Rapprochement par identifiant matériel (numéro de série, adresse MAC) quand les deux le donnent.
- Sinon, fusion proposée et confirmée à la main : jamais sur la seule ressemblance des noms.
- Le chemin local passe avant le cloud ; les capacités absentes d'un chemin viennent de l'autre.
- `ref`, nom et pièce restent ceux de l'équipement existant.

## After the camera live view works

- [ ] Optional password protecting camera images, live view and thermostat settings
  (morfDesktop has to support it too).
- [ ] Turn the "Integrations" menu into a configuration menu.
- [ ] Rename the "Events" tab to a journal, keep it bounded, add export and clear.
