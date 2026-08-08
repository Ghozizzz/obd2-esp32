# Next steps

Where things stand: transport/PID/fuel-calc logic, the FreeRTOS poll task,
the QSPI/NV3041A display driver, and the LVGL HUD screen are all written and
committed. **None of it has been compiled** — there's no C++ toolchain on
this machine, so everything so far is hand-reviewed, not build-verified.
That's the very next thing to fix.

## 1. Install PlatformIO

On a machine with Python (this one has 3.13):

```sh
pip install -U platformio
pio --version   # sanity check
```

Or install the PlatformIO IDE extension for VS Code instead, if you'd
rather work there — either drives the same `platformio.ini`.

## 2. Build the logic-only tests first (fast, no hardware, isolates bugs)

```sh
pio test -e native
```

This only compiles `fuel_calc.cpp` + `pids.cpp` + `test/test_fuel_calc/`.
If this fails, the bug is in plain C++ logic, not board/library setup —
fix it here before touching the ESP32 build. Expected result: 8 passing
assertions (see `test/test_fuel_calc/test_fuel_calc.cpp`), including the
worked example from `obd2/CLAUDE.md` §7 (MAF 6 g/s @ 90 km/h → ~45.7 km/L).

## 3. Build the firmware

```sh
pio run -e qspi_nv3041a
```

Do **not** flash yet — just get it compiling. Likely first-build failure
points, roughly in order of likelihood:

- **Arduino_GFX API mismatch** (`display.cpp`) — the `Arduino_ESP32QSPI` /
  `Arduino_NV3041A` constructor calls were checked against a working example
  for this exact board, but library versions drift. If the signature
  doesn't match, check the installed version's header
  (`.pio/libdeps/qspi_nv3041a/GFX Library for Arduino/src/Arduino_NV3041A.h`)
  for the current constructor.
- **LVGL not finding `lv_conf.h`** — should be handled by the
  `LV_CONF_INCLUDE_SIMPLE` build flag in `platformio.ini` plus
  `include/lv_conf.h` being on the include path. If LVGL complains it can't
  find `lv_conf.h`, double check that flag survived and that
  `include/lv_conf.h`'s `#if 0` was actually flipped to `#if 1` (line 15).
- **FreeRTOS/task API differences** in `obd_service.cpp` — should be stable
  across arduino-esp32 core versions, but worth a look if errors cluster
  there.

Fix whatever comes up; that's expected and fine — this is the first real
compile.

## 4. First flash — display only

Before trusting the OBD/WiFi path, confirm the panel itself works:
temporarily comment out `connectWifi()` and `obd.start()` in
`src/main.cpp`'s `setup()` so it only runs `Display::init()` +
`HudScreen::init()`. Flash it:

```sh
pio run -e qspi_nv3041a -t upload -t monitor
```

You should see the black HUD screen with "Connection lost..." (since
`ObdService` never started, `snapshot().connected` stays false). If the
screen stays blank/garbled, that's a display pin/driver problem — isolate
it here rather than debugging it tangled up with WiFi/OBD issues.

## 5. Re-enable WiFi + OBD, test against the real adapter

Un-comment what you disabled in step 4. Edit `kAdapterSsid` /
`kAdapterPassword` in `src/main.cpp` to match your ELM327 adapter's WiFi AP
(and `host`/`port` in the `Elm327Transport` constructor if your adapter
doesn't use the default `192.168.0.10:35000`). Flash again and watch the
Serial monitor — `main.cpp` logs one status line per second
(`conn=... maf=... speed=...`), which is enough to tell whether PID reads
are actually succeeding before trusting the on-screen numbers.

## 6. After that works

See the fuller "Plan / next steps" list at the bottom of
[README.md](README.md) — GT911 touch, a settings screen with NVS-persisted
adapter host/port, and (optional) the bar-graph HUD template are the
remaining pieces, all deferred until the above is confirmed working on
real hardware.
