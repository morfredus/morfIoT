# Contrat `morfiot/1`

API HTTP de morfIoT, JSON, sur le réseau local. Un consommateur trouve le service par la capacité
morfBeacon **`iot_control`** et lit le port dans `status_port` : ne jamais coder 8796 en dur.

Dans ce contrat, les champs ne disparaissent pas et ne changent pas de sens. Des champs et des
capacités peuvent s'ajouter : ignorer ce qui n'est pas connu.

## Équipement

```json
{
  "id": "3f0c…", "ref": "salon.lampe", "name": "Lampe", "room": "Salon",
  "type": "light", "integration": "tuya",
  "capabilities": ["switch", "brightness", "color_temperature", "color"],
  "state": { "on": true, "brightness": 65, "color_temperature": 3000 },
  "reachable": true, "last_seen": 1798000000
}
```

`id` ne change jamais. `ref` est lisible, modifiable explicitement, et ne suit pas un changement
de nom. `error` est présent quand l'équipement est injoignable. Les paramètres techniques et les
secrets ne sont jamais servis. `address` (adresse IP) est présent pour un
équipement joignable directement sur le réseau ; absent derrière un pont ou un service distant.

## Capacités

| Capacité | Valeur d'une commande | Champs d'état |
|---|---|---|
| `switch` | `true` / `false` | `on` |
| `brightness` | 1 à 100 | `brightness` |
| `color_temperature` | 2000 à 6500 (kelvins) | `color_temperature` |
| `color` | `{"h": 0-360, "s": 0-100}` | `color`, `mode` |
| `thermostat` | 5 à 25 (°C), ou `null` = programme | `target`, `mode`, `heating` |
| `scene` | un `id` de `state.scenes` | `scenes` : `[{ "id", "name" }]` |
| `sensor` | aucune (lecture) | `temperature`, `humidity`, `alarm`, `co_ppm`, `battery_level` (0 à 3, cloud), `battery_low` ou `battery_percent` (local), `fault`, `muted`, `end_of_life` |

Scènes : celles du pont Hue (le rappel agit sur toute leur pièce ou zone) et les effets de la
lampe ; pour Tuya, des ambiances selon les réglages de la lampe, et des animations sur les bandes
adressables. La liste vient toujours de `state.scenes` : ne pas la supposer.

Caméras : la commande `{"capability": "refresh", "value": true}` relit l'image tout de suite, sans
réveiller la caméra. `state.image` est la dernière image connue, `state.event_image` celle du
dernier événement, chacune avec son heure (`image_time`, `event_image_time`).

## Routes

| Route | Rôle |
|---|---|
| `GET /api/v1/devices[?room=&capability=]` | liste, `{"devices": [...]}` |
| `GET /api/v1/devices/{ref ou id}` | un équipement |
| `POST /api/v1/devices` | ajouter : `integration`, `native_id`, `name`, `room`, `type`, `capabilities`, `params` |
| `PATCH /api/v1/devices/{ref}` | `name`, `room`, `ref`, `type`, `params` (fusionnés) |
| `DELETE /api/v1/devices/{ref}` | retirer |
| `POST /api/v1/devices/{ref}/commands` | `{"capability": "brightness", "value": 65}` |
| `POST /api/v1/devices/{ref}/live` | caméra : ticket du direct (WebRTC), à courte durée |
| `GET /api/v1/events?since=N` | `{"events": [...], "last_seq": M}` |
| `GET /api/v1/integrations` | état de configuration |
| `POST /api/v1/integrations/{nom}/setup` | identifiants, appairage |
| `POST /api/v1/integrations/{nom}/discover` | équipements proposés |

Plus `GET /status` et `GET /healthz`.

La réponse à une commande arrive après la réponse de l'appareil : `{"ok": true}`, ou
`{"ok": false, "error": "..."}`. L'état rafraîchi suit à la lecture suivante.

Les événements (500 au plus, en mémoire, remis à zéro au redémarrage) ont les genres `added`,
`updated`, `removed`, `reachable`, `unreachable`, `state`, `alarm`, `command`, `command_failed`. Un
`last_seq` inférieur au dernier connu signale un redémarrage.

## Erreurs

| HTTP | `error` |
|---|---|
| 400 | `unsupported_capability`, `out_of_range`, `invalid_ref`, `invalid_json`, `missing_native_id`, `missing_local_key` |
| 403 | `cross_origin_forbidden` |
| 404 | `unknown_device`, `unknown_integration`, `not_found` |
| 409 | `already_registered` |
| 502 | message lisible : l'appareil ou le service du fabricant n'a pas suivi |

## Écritures depuis un navigateur

Une écriture portant un en-tête `Origin` étranger est refusée, et aucune réponse n'autorise le
cross-origin. Une application native n'est pas concernée ; une page web doit être servie par
morfIoT lui-même.
