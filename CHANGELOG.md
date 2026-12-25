# Changelog - morfIoT

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
[semantic versioning](https://semver.org/).

## [0.7.1] - 2026-12-25

### Fixed

- morfBeacon 0.9.1: a service moved to another port returns to its preferred port once it is free.

## [0.7.0] - 2026-12-25

### Added

- Live view of X-Sense cameras in the browser (WebRTC, `live.html`): morfIoT only supplies the
  short-lived ticket. It plays inside the camera card, can go full screen, stops after one minute
  and needs the X-Sense cloud.
- Cameras: refresh button; `state.event_image` alongside `state.image`, with the image the camera
  pushed last; the admin page offers the choice.
- The admin page stays on the same tab, room and system after a reload.

## [0.6.0] - 2026-12-25

### Added

- `scene` capability. Hue: the scenes stored in the bridge (recalling one acts on its whole room or
  zone) and the light effects; scenes sharing a name carry their room or zone. Tuya: white ambiances, colour ambiances, and animations for
  addressable strips. The admin page shows them in a drop-down list.

## [0.5.1] - 2026-12-24

### Fixed

- Crash on Linux when the X-Sense base station said goodbye to the local MQTT server, or when a
  connection was refused: the client was destroyed while still in use.

## [0.5.0] - 2026-12-24

### Added

- X-Sense cameras, through the X-Sense cloud: latest thumbnail, last detected motion and count over
  24 hours, battery level. No live view, and no call wakes a camera. An account linked by an
  earlier version keeps its sensors but must be linked again for the cameras.

## [0.4.0] - 2026-12-24

### Added

- Sensor alerts through morfNotify (found by its `notification` capability): smoke or water alarm
  and its end, low battery, fault, end of life, and a sensor silent for 30 minutes. New
  `alerts` section in the configuration.

## [0.3.2] - 2026-12-24

### Fixed

- X-Sense: as soon as the base station is disconnected from the local MQTT server, its last local
  values no longer hide the cloud ones (they could for up to 35 minutes, for instance after the
  host changed IP address).

## [0.3.1] - 2026-12-24

### Fixed

- Thermometers and water detectors are now read locally: the SBS50 publishes them as one grouped
  message per device (`xsense/sbs50/<device>/state`), which was ignored.
- A low battery reported in that format would have been read as fine.

## [0.3.0] - 2026-12-24

### Added

- Local X-Sense path: a small MQTT server receives what the SBS50 base station publishes on the
  LAN. Local values come first; the cloud only completes them, on its own thread, so a slow or
  unreachable cloud never delays a local reading.
- Admin page tabs: one per room for devices, one per system for integrations. A room with an
  alarm is flagged.
- `xsense-mqtt-seen.json` in the state directory records the last message of each topic, to see
  what a given base station really publishes.

## [0.2.0] - 2026-12-24

### Added

- X-Sense sensors (smoke, CO, heat, water, thermometers), read only, through the unofficial cloud
  service of the X-Sense app. Alarms also appear in the event log.

## [0.1.1] - 2026-12-24

### Added

- tado X homes (rooms) are supported next to V3 zones.

### Fixed

- Tuya commands failed at random: a connection slower than 100 ms was given up. The full timeout
  now applies, and the connection is retried.
- A switch could turn on and never off: the state now follows an accepted command at once.

### Changed

- Buttons react to the press, blink while the device answers, and errors stay visible.

## [0.1.0] - 2026-12-24

### Added

- First version: device registry with rooms and capabilities, `morfiot/1` HTTP API, web
  administration page, morfBeacon announce with the `iot_control` and `web_ui` capabilities.
- Tuya LAN 3.5 integration (lights and plugs), Philips Hue local API v2, Tado V3 cloud
  (zone thermostats).
- Automatic port fallback when 8796 is taken.
