# obd2-esp32-hud

A standalone fuel-economy dash HUD for a **Guition JC4827W543C** (ESP32-S3,
4.3" 480x272, GT911 capacitive touch), talking to the same WiFi ELM327
adapter as the Flutter app in [`../obd2`](../obd2). This is a separate repo
so the two can be developed/committed independently, kept as a sibling
folder so it's easy to copy logic across while porting.

**Scope**: only the fuel-economy HUD (what `hud_view.dart`'s big-number
template shows) is ported — live km/L, throttle, speed, L/h, RPM, no-MAF
banner, connection-lost state. Trip logging, cost tracking, vehicle
profiles, CSV import, the bar-graph HUD template, mirror mode, and settings
UI all stay in the phone app / are future work here; this firmware has no
persistent trip storage and no touch input yet.

Why a rewrite and not a port in the usual sense: the ESP32-S3 is a
microcontroller (FreeRTOS, no OS, a few hundred KB RAM + PSRAM) — it cannot
run the Flutter/Dart engine at all. The transport, PID-decode, and
fuel-economy math are pure logic with no Flutter dependency, so those port
almost line-for-line into C++. The UI is rebuilt in LVGL.

## Display: confirmed

Physically checked on this unit: the FPC cable from mainboard to panel is
narrow (~8-10 pins) → **QSPI panel, NV3041A controller**. `env:qspi_nv3041a`
in `platformio.ini` (also the `default_envs`) targets this and is what
`display.cpp` is written against.

An alternate RGB-parallel pinout (Sunton `ESP32_4827S043`-style) is
documented for some boards sharing this model name, and `env:rgb_parallel`
is kept in `platformio.ini` for reference only — it is **not** used on this
unit and `display.cpp`/`hud_screen.cpp` do not support it.

Pins in use (QSPI):

- Display (QSPI): CS 45, SCK 47, D0 21, D1 48, D2 40, D3 39, Backlight 1
- Touch (GT911, not wired up yet): SDA 8, SCL 4, RST 38, INT 3

## Board facts (confirmed)

- ESP32-S3-WROOM-1, dual-core 240MHz
- **4MB flash / 8MB PSRAM** (not 16MB — tight fit with LVGL + WiFi;
  `platformio.ini` uses `huge_app.csv` for a bigger app partition since we
  don't need an OTA slot)
- 480x272, GT911 capacitive touch (unused by this firmware so far)
- WiFi + Bluetooth (BLE only — no Classic/SPP, irrelevant here since we're
  using the adapter's WiFi mode)

## Architecture

```
ELM327 adapter (WiFi AP, e.g. 192.168.0.10:35000)
        │ TCP socket, ASCII AT/PID commands
        ▼
Elm327Transport            (src/obd_transport.cpp)  — blocking, one task owns it
        │
        ▼
ObdService                 (src/obd_service.cpp)     — FreeRTOS task, poll loop
   • checks PID 0100 MAF-support bitmask on connect
   • polls speed/throttle/rpm/maf (or map+iat speed-density estimate)
   • computes km/L, L/h, session avg km/L    (fuel_calc.cpp)
   • writes into a mutex-protected ObdData struct
        ▼
main.cpp (loop())          — HudScreen::update() + Display::tick() every ~5ms,
                              plus a 1Hz Serial log line
        ▼
Display (src/display.cpp)  — Arduino_GFX QSPI/NV3041A panel + LVGL init/flush
        ▼
HudScreen (src/hud_screen.cpp) — the actual widgets (LVGL)
```

| File | Ported from | Status |
|---|---|---|
| `include/fuel_calc.h` / `src/fuel_calc.cpp` | `obd2/lib/fuel_calc.dart` | done |
| `include/pids.h` / `src/pids.cpp` | `obd2/lib/pids.dart` | done |
| `include/obd_transport.h` / `src/obd_transport.cpp` | `obd2/lib/obd_transport.dart` + `wifi_transport.dart` | done (WiFi only; raw CAN monitor mode not ported) |
| `include/obd_service.h` / `src/obd_service.cpp` | `obd2/lib/obd_service.dart` | done |
| `include/display.h` / `src/display.cpp` | — (new, no Dart equivalent) | done for QSPI/NV3041A; touch not wired up |
| `include/hud_screen.h` / `src/hud_screen.cpp` | `obd2/lib/hud_view.dart` (big-number template only) | done; layout redrawn for 480x272 landscape, see file header comment for deviations |
| `src/main.cpp` | `obd2/lib/hud_screen.dart` (partial) | wires WiFi + ObdService + Display + HudScreen together |

**Not yet ported / out of scope for now**: `hud_view.dart`'s bar-graph
template, the mirror-for-windshield transform, the back button/navigation,
`obd_settings.dart` (adapter host/port + hudColor are hardcoded in
`main.cpp`/`hud_screen.cpp` for now), GT911 touch input.

## Build

Requires [PlatformIO](https://platformio.org/) (`pip install -U platformio`
or the VS Code extension) — **not installed on this machine**, so none of
this code has been compiled yet, only hand-reviewed against the Dart
source. First thing to do on a machine with PlatformIO: `pio test -e native`
to check the hardware-free logic, then `pio run -e qspi_nv3041a` to check
everything else actually compiles — expect to have to fix real build errors
(wrong Arduino_GFX API names/signatures are the most likely culprit; the
`Arduino_ESP32QSPI`/`Arduino_NV3041A` constructor calls in `display.cpp`
were checked against a working example for this exact board, but versions
drift).

```sh
# host-side unit tests for the pure logic, no hardware needed:
pio test -e native

# build/flash the firmware (env:qspi_nv3041a is the default):
pio run -t upload -t monitor
```

Before first upload, edit `kAdapterSsid` / `kAdapterPassword` in
`src/main.cpp` to match your ELM327 adapter's WiFi AP.

## Plan / next steps

1. ~~Scaffold project, port transport + PID decode + fuel-calc logic~~ done
2. ~~Confirm display variant~~ done — QSPI/NV3041A
3. ~~Write display driver + LVGL HUD screen~~ done, unverified (no compiler on this machine yet)
4. **Install PlatformIO and get it actually building** — first real hardware milestone
5. Bring up the panel alone first if the full firmware doesn't come up clean (isolate display bring-up from WiFi/OBD bring-up)
6. Validate WiFi + ELM327 connection via the Serial log line in `main.cpp`
7. GT911 touch + a minimal settings screen (adapter host/port, mirroring `obd_settings.dart`), stored in NVS
8. Consider the bar-graph HUD template and session-average marker if wanted

Step-by-step walkthrough for where things stand right now (install →
build → flash-display-only → flash-with-OBD): see
[NEXT_STEPS.md](NEXT_STEPS.md).

## Accuracy notes

Same as the Flutter app (see `obd2/CLAUDE.md` §8) — AFR fixed at 14.7,
gasoline density 745 g/L, speed-density path (VE=0.85) tuned for the Nissan
QR25DE (2.488L). Change the constants in `include/fuel_calc.h` for a
different engine/fuel.
