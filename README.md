# morfIoT

*Read in another language: **English** (this document) · [Français](README.fr.md).*

[![Version](https://img.shields.io/badge/version-0.1.0-blue)](CHANGELOG.md)
![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus)
![Qt](https://img.shields.io/badge/Qt-6-41CD52?logo=qt)
![Build](https://img.shields.io/badge/CMake-3.21+-064F8C?logo=cmake)
![License](https://img.shields.io/badge/License-GPL--3.0--only-blue)

**morfIoT talks to the connected objects of the home, whatever their vendor.**

Other morfSystem components deal with devices, rooms and capabilities, never with vendor
protocols. It communicates and does not automate: no scenes, schedules or rules.

## Integrations

| Integration | Scope | Proven on real hardware |
|---|---|---|
| Tuya (LAN, protocol 3.5) | lights, LED strips, plugs | protocol taken from LanAtlas; this build, no |
| Philips Hue (local API v2) | bridge lights | no |
| Tado V3 (cloud) | zone thermostats | no |

Matter and Tado X are not supported. Every integration is tested against a fake device, which
proves the logic, not the behaviour of a real firmware.

## Build

Needs Qt 6 (Core, Gui, Network). morfBeacon is vendored under `third_party/morf/beacon`.

```sh
cmake --preset mingw        # or linux / linux-arm64
cmake --build --preset mingw
ctest --test-dir build-mingw
```

## Install and configure

```sh
sudo ./service.py install
```

Then open `http://<machine>:8796/`, tab **Intégrations**: import Tuya local keys, pair the Hue
bridge after pressing its button, or link a Tado account.

## Limits

- Trusted LAN, no authentication, like the rest of the ecosystem: any machine on the network can
  send commands.
- Heating setpoints are bounded to 5-25 °C.
- Tado rate limits requests: zones are read every 30 minutes.

## Documentation

API contract: [`docs/fr/API.md`](docs/fr/API.md) (French).

## License

GPL-3.0-only - © 2026 morfredus.
