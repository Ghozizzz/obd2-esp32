# obd2-esp32-hud

A standalone fuel-economy dash HUD for a **Guition JC4827W543C** (ESP32-S3,
4.3" 480x272, GT911 capacitive touch), talking to the same WiFi ELM327
adapter as the Flutter app in [`../obd2`](../obd2). This is a separate repo
so the two can be developed/committed independently, kept as a sibling
folder so it's easy to copy logic across while porting.

**Scope**: only the fuel-economy HUD (what `hud_view.dart`'s big-number
template shows) is ported — live km/L, throttle, speed, L/h, RPM, no-MAF
banner, connection-lost state — plus on-device trip logging, GT911 touch, an
on-screen settings/WiFi/trip-history UI, a `MIR` button that mirrors the
display for windshield-reflection use, and a `ROT` button for upside-down
mounting. Both display choices persist across restarts. Cost tracking, vehicle profiles, CSV
import, and the bar-graph HUD template stay in the phone app / are future
work here.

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
- Touch (GT911): SDA 8, SCL 4, RST 38, INT 3

**Panel orientation/polarity — verified on the physical unit, don't change
these from the datasheet:** `rotation = 0`, `ips = true`. Note `ips=true` does
not mean "this is an IPS panel"; it means the panel's natural polarity is
inverted, and it is what makes `tftInit()`'s closing `invertDisplay(false)`
send `INVON` and render colors correctly. The opposite pair (`rotation 2`,
`ips false`) was committed earlier with a comment claiming it was hardware
confirmed — it was not, and it renders the HUD upside down with every color
complemented (black↔white, yellow↔blue). `touch.cpp`'s mapping is calibrated
to rotation 0.

If a panel ever looks wrong again, don't guess-and-reflash: the serial
commands `rot0` / `rot2` and `inv0` / `inv1` toggle both settings live, so all
four combinations can be checked against the actual screen in seconds.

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
template, the back button/navigation,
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

9. ~~On-screen trip history list~~ done — `SET` → `Trip History`

Step-by-step walkthrough for where things stand right now (install →
build → flash-display-only → flash-with-OBD): see
[NEXT_STEPS.md](NEXT_STEPS.md).

## Trip history

`TripLog` (`src/trip_log.cpp`) records each drive's distance, fuel and
duration. Two constraints shape it, both worth understanding before changing
anything:

**No clock.** The board has no RTC, and the only WiFi it joins is the
adapter's own AP, which has no internet — so SNTP is unavailable and every
boot starts at zero. Trips carry a monotonic id and their own elapsed time,
not a date. Consequence: trips can never be auto-merged, because the firmware
cannot tell whether it was off for 20 seconds or 3 days. **A fuel stop splits
a drive into two trips.** Fixing this properly means a DS3231 on the spare
I2C bus (SDA 8 / SCL 4, shared with GT911).

**No graceful shutdown.** Power comes from the cigarette-lighter socket,
which dies with the ignition — the supply collapses mid-instruction, `loop()`
gets no final pass, and nothing can be flushed "on stop". So the live trip is
journalled to `/current.csv` every 10 s, and the *next* boot promotes the last
intact line to a finished trip in `/trips.csv`. This recovery path runs on
every single drive, not just after crashes. Worst-case loss is one checkpoint
interval (~250 m at highway speed).

Storage is **LittleFS on internal flash**, not the TF card: a power cut
mid-write to a FAT-formatted SD card can corrupt the allocation table and
lose everything on it, whereas LittleFS is designed to be power-loss safe.
The 896 KB `spiffs` partition in `huge_app.csv` holds ~20k trips.

**TF card export is disabled** (`kSdExportEnabled` in `src/trip_log.cpp`)
pending pin verification, and has never run on hardware. The concern is not
bus contention — the card is on HSPI/SPI3_HOST while the panel drives
SPI2_HOST — but that `display.cpp` passes `GFX_NOT_DEFINED` for RST, so the
panel's reset line sits on a board pin the display driver never touches. If
that pin is one of the four assumed TF pins, bringing the bus up would reset
the panel out from under `Display::init()`. Confirm the pinout against a
schematic before enabling. Trip history does not depend on the card.

Trips start on the first sample with `rpm > 0`, not at boot: the lighter
socket is live in accessory position too, and gating on boot would log a
phantom 0 km trip every time the key is turned without starting the engine.
Trips under 0.1 km and 0.01 L are dropped.

**Viewing it on the HUD:** tap `SET` (top-right) → `Trip History`
(`src/trips_screen.cpp`). Newest first, with the drive in progress shown at
the top in orange — it stays there until the next boot promotes it, since a
trip is only finished by the power cut that ends it. The header totals every
stored trip; the list itself is capped at 50 rows, because rows are LVGL
objects and flash holds far more trips than are worth scrolling on a 272px
screen. "Back" returns to the HUD rather than to Settings — there is still no
navigation stack.

Serial commands: `trips` prints the full history and the drive in progress,
`cleartrips` erases everything. Note that recording is active in demo mode
too, so the path can be exercised on the desk — run `cleartrips` before the
first real drive.

The assumed TF card pins (`CS 10 / MOSI 11 / SCK 12 / MISO 13`) are the
documented Guition pinout, **not verified against a schematic** — see the
warning above. The card is on HSPI (SPI3_HOST) since the panel drives
SPI2_HOST, so bus contention was not the problem; a shared control line was.

## Accuracy notes

Same as the Flutter app (see `obd2/CLAUDE.md` §8) — AFR fixed at 14.7,
gasoline density 745 g/L, speed-density path (VE=0.85) tuned for the Nissan
QR25DE (2.488L). Change the constants in `include/fuel_calc.h` for a
different engine/fuel.
