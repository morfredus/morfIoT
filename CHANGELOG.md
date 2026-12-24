# Changelog - morfIoT

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
[semantic versioning](https://semver.org/).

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
