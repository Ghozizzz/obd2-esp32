# PlatformIO Makefile Design

## Goal

Provide short, memorable commands to build, upload, monitor, test, and clean the ESP32-S3 HUD firmware.

## Design

Add a root-level `Makefile` that delegates all configuration to the existing `platformio.ini`. The default firmware environment remains `qspi_nv3041a`, and Serial Monitor continues to use the configured 115200 baud rate.

The Makefile exposes these phony targets:

- `build`: compile the default firmware environment.
- `upload`: compile and upload the firmware.
- `monitor`: open the serial monitor.
- `run`: upload, then open the serial monitor.
- `test`: run native host-side tests.
- `clean`: clean PlatformIO build artifacts.

PlatformIO remains the sole source of board, environment, upload, and monitor settings.

## Error Handling

Each target directly returns PlatformIO's exit status. `run` opens the monitor only when upload succeeds.

## Verification

Use Make's dry-run mode to verify each command expansion without requiring connected hardware. Run the native tests and firmware build when PlatformIO is installed.
