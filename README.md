# obd2-esp32-hud

A standalone fuel-economy dash HUD for a **Guition JC4827W543C** (ESP32-S3,
4.3" 480x272, GT911 capacitive touch), talking to the same WiFi ELM327
adapter as the Flutter app in [`../obd2`](../obd2). This is a separate repo
so the two can be developed/committed independently, kept as a sibling
folder so it's easy to copy logic across while porting.

**Scope**: only the fuel-economy HUD (what `hud_screen.dart` shows) is being
ported — live km/L, throttle, speed, L/h, RPM, no-MAF banner. Trip logging,
cost tracking, vehicle profiles, CSV import etc. stay in the phone app; this
firmware has no persistent trip storage.

Why a rewrite and not a port in the usual sense: the ESP32-S3 is a
microcontroller (FreeRTOS, no OS, a few hundred KB RAM + PSRAM) — it cannot
run the Flutter/Dart engine at all. The transport, PID-decode, and
fuel-economy math are pure logic with no Flutter dependency, so those port
almost line-for-line into C++ (done — see below). The UI is rebuilt in LVGL.

## Which display do I have? — READ BEFORE WIRING UP THE PANEL

Community docs for "JC4827W543"/"JC4827W543C" disagree on the display
interface, because Guition has shipped at least two revisions under similar
names:

- **QSPI panel, NV3041A controller** — narrow ~8-10 pin FPC cable from
  mainboard to panel. This matches the dedicated teardown of the `-C`
  (capacitive touch) SKU at [atomic14.com](https://www.atomic14.com/esp32/boards/guition-jc4827w543/).
  `env:qspi_nv3041a` in `platformio.ini` targets this.
- **RGB-parallel panel** (Sunton `ESP32_4827S043`-style pinout: separate
  DE/VSYNC/HSYNC/PCLK + R/G/B lines) — wide ~24-40 pin FPC cable. Documented
  for a JC4827W543 board in [OldNKrusty's PlatformIO guide](https://github.com/OldNKrusty/JC4827W543-ESP32S3-Guide).
  `env:rgb_parallel` targets this.

**Before writing display code**: open the board and look at the ribbon cable
between the mainboard and the screen. Narrow cable (~8-10 wires) → QSPI/
NV3041A. Wide ribbon (~24+ wires) → RGB parallel. If you bought it new,
photos in the listing description are usually good enough — no need to
disassemble anything.

Everything in this repo except the (not-yet-written) LVGL panel driver is
display-agnostic and works under either `platformio.ini` env.

Reference pin tables (unverified against your physical unit — confirm before
using):

**QSPI (NV3041A)** — CS 45, SCK 47, D0 21, D1 48, D2 40, D3 39, Backlight 1.
GT911 touch: SDA 8, SCL 4, RST 38, INT 3.

**RGB parallel** — DE 40, VSYNC 41, HSYNC 39, PCLK 42, R0-R4
{45,48,47,21,14}, G0-G5 {5,6,7,15,16,4}, B0-B4 {8,3,46,9,1}, Backlight 2.
GT911 touch: SDA 8, SCL 4, INT 3, RST 38.

## Board facts (confirmed)

- ESP32-S3-WROOM-1, dual-core 240MHz
- **4MB flash / 8MB PSRAM** (not 16MB — this is a tight fit with LVGL + WiFi;
  `platformio.ini` uses `huge_app.csv` for a bigger app partition since we
  don't need an OTA slot)
- 480x272, GT911 capacitive touch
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
main.cpp (loop())          — currently prints snapshot() to Serial
        ▼  (TODO)
LVGL HUD screen             — pending display-variant confirmation above
```

| File | Ported from | Status |
|---|---|---|
| `include/fuel_calc.h` / `src/fuel_calc.cpp` | `obd2/lib/fuel_calc.dart` | done |
| `include/pids.h` / `src/pids.cpp` | `obd2/lib/pids.dart` | done |
| `include/obd_transport.h` / `src/obd_transport.cpp` | `obd2/lib/obd_transport.dart` + `wifi_transport.dart` | done (WiFi only; raw CAN monitor mode not ported) |
| `include/obd_service.h` / `src/obd_service.cpp` | `obd2/lib/obd_service.dart` | done |
| `src/main.cpp` | `obd2/lib/hud_screen.dart` (partial) | Serial-only stub; LVGL not wired up |

## Build

Requires [PlatformIO](https://platformio.org/) (`pip install -U platformio`
or the VS Code extension) — not installed on this machine yet.

```sh
# host-side unit tests for the pure logic, no hardware needed:
pio test -e native

# once you've confirmed the display variant above:
pio run -e qspi_nv3041a -t upload -t monitor
# or
pio run -e rgb_parallel -t upload -t monitor
```

Before first upload, edit `kAdapterSsid` / `kAdapterPassword` in
`src/main.cpp` to match your ELM327 adapter's WiFi AP.

## Plan / next steps

1. ~~Scaffold project, port transport + PID decode + fuel-calc logic~~ done
2. **Confirm display variant** (see above), pick a `platformio.ini` env
3. Bring up the panel + touch alone (vendor/library demo) before touching OBD code
4. Validate WiFi + ELM327 connection via the current Serial-only `main.cpp`
5. Build the LVGL HUD screen (big km/L label, throttle/speed/L·h/RPM,
   no-MAF banner) mirroring `hud_screen.dart`
6. Wire LVGL screen to `ObdService::snapshot()` on an `lv_timer` (~200-300ms)
7. Settings: NVS-persisted adapter host/port, mirroring `obd_settings.dart`

## Accuracy notes

Same as the Flutter app (see `obd2/CLAUDE.md` §8) — AFR fixed at 14.7,
gasoline density 745 g/L, speed-density path (VE=0.85) tuned for the Nissan
QR25DE (2.488L). Change the constants in `include/fuel_calc.h` for a
different engine/fuel.
