# morfIoT

*Read in another language: **English** (this document) · [Français](README.fr.md).*

[![Version](https://img.shields.io/badge/version-0.7.1-blue)](CHANGELOG.md)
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
| Tuya (LAN, protocol 3.5) | lights, LED strips, plugs, ambiances and animations | white light; addressable strip and colour, no |
| Philips Hue (local API v2) | bridge lights, scenes and effects | colour light |
| tado V3 and X (cloud) | zone or room thermostats | tado X: discovery |
| X-Sense (local through the SBS50 base, cloud as a complement) | sensors, read only | STH51, XS01-M, SWS0A |

Matter is not supported. Every integration is tested against a fake device, which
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
bridge after pressing its button, link a Tado account, point the X-Sense SBS50 base at morfIoT's MQTT server (values shown in the X-Sense card),
optionally link an X-Sense account (the password is not stored).

## Cameras

X-Sense cameras are read through the X-Sense cloud: latest thumbnail, last motion, 24 h count and
battery. No local stream exists; reading does not wake the camera. The image can be refreshed, and
you choose between the latest one and the latest event one (refreshing does not take a new photo).

**Live view** (`live.html#<ref>`): the browser talks WebRTC with the camera through the X-Sense
signalling server; morfIoT only supplies the short-lived ticket, without the account token. It
plays inside the camera card, can go full screen,
wakes the camera (battery), stops after one minute, needs Internet and relies on an unofficial
protocol. Like the rest of the page, anyone on the LAN can open it.

## Alerts

When a morfNotify is on the network, morfIoT reports sensor alarms (and their end), low battery,
fault, end of life and a sensor silent for 30 minutes. Each fact is reported once. Without
morfNotify nothing blocks. `"alerts": {"enabled": false}` turns them off.

## Limits

- Trusted LAN, no authentication, like the rest of the ecosystem: any machine on the network can
  send commands.
- Heating setpoints are bounded to 5-25 °C.
- Tado rate limits requests: zones are read every 30 minutes.
- Local X-Sense: plain MQTT on port 1883, as the base station requires. States are repeated every
  15 minutes; a silent sensor is reported absent after 35. Wi-Fi devices without a base station
  do not go this way. Pairing sensors stays in the X-Sense app.
- The X-Sense cloud is optional and read separately: when it is down, local readings are not delayed.
- The X-Sense cloud has no official API: the integration follows
  [python-xsense](https://github.com/theosnel/python-xsense) and may break without notice. Values
  are read every minute, this is not an alarm system.
- The page is plain HTTP: a typed password crosses the local network unencrypted.

## Documentation

API contract: [`docs/fr/API.md`](docs/fr/API.md) (French).

## License

GPL-3.0-only - © 2026 morfredus.
