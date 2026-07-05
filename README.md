# Touch Clock

A minimalist bedroom clock built on an ELECROW 7" ESP32 HMI display.
The screen stays off most of the time — tap it to see the time in a soft dark maroon glow, or check the morning weather without any digging through a phone.

## Features

- **Tap to wake** — screen is off by default; a tap fades the backlight up quickly and shows the time
- **Auto-sleep** — fades back to black gradually after a few seconds of inactivity
- **WiFi time sync** — pulls accurate time via NTP on boot and once every 24 hours
- **Automatic DST handling** — uses a POSIX TZ string (`PST8PDT,M3.2.0,M11.1.0`) so daylight saving transitions are handled automatically, no manual offset changes required twice a year
- **Morning weather window (7–10am)** — screen stays lit showing current temp, today's high, forecast condition, and chance of rain (via the free [Open-Meteo](https://open-meteo.com) API, no key required). Tapping during this window shows the time briefly, then reverts to weather.
- **On-screen error states** — WiFi or time-sync failures replace the display text instead of crashing or displaying stale/wrong data, and automatically clear once resolved
- **Weather retry logic** — if the morning weather fetch fails, it retries periodically until it succeeds, then locks in for the day

## Hardware

| Component | Details |
|---|---|
| Board | ELECROW ESP32 Display, 800×480, 7" HMI (ESP32-S3-WROOM, RGB parallel TFT + capacitive touch) |
| Display driver | LovyanGFX (custom `LGFX` class for the RGB parallel interface) |
| Graphics | LVGL 8.3.3 |
| IO expander | PCA9557 (required init sequence for this board's V3.0 hardware) |

## Software Setup

1. **Arduino IDE 2.x**, with ESP32 board support installed via Boards Manager
   - Additional Boards Manager URL: `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
   - **Core version: 2.0.14** — newer versions currently break the RGB parallel display's interrupt allocation on this board. Install this specific version via Boards Manager's version dropdown.
2. **Libraries** (Library Manager):
   - `lvgl` — **version 8.3.3 specifically** (9.x is not compatible with this project's code)
   - `ArduinoJson` (for parsing weather API responses)
   - PCA9557 library, plus this board's LovyanGFX/touch driver files (see ELECROW's example repo for this board model)
3. **Board settings** (Tools menu) — see `sketch.yaml` for the exact verified configuration. Key non-default settings:
   - Partition Scheme: `Huge APP (3MB No OTA/1MB SPIFFS)` — LVGL needs the extra app space
   - PSRAM: `OPI PSRAM` — required for the display buffer
   - USB CDC On Boot: `Enabled` — needed for Serial Monitor output
   - Upload Speed: `115200` — some USB cables/chips can't sustain the default 921600 reliably

If you open this project on a new machine, Arduino IDE 2.x should pick up `sketch.yaml` and auto-configure the board, core version, and libraries.

## Project Files

- touch-clock.ino       — main sketch
- touch.h               — touch controller driver (GT911, provided by board vendor)
- secrets.h             — WiFi credentials + coordinates (NOT committed — see below)
- secrets.h.example     — template for secrets.h
- sketch.yaml           — Arduino IDE project settings (board, core version, libraries)
- .gitignore            — excludes secrets.h from version control

## Setting Up Secrets

This project keeps WiFi credentials and location coordinates out of version control.

1. Copy `secrets.h.example` to `secrets.h`
2. Fill in your own WiFi SSID/password and latitude/longitude
3. `secrets.h` is gitignored and will never be committed

```cpp
#define SECRET_SSID "your_wifi_name"
#define SECRET_PASSWORD "your_wifi_password"
#define SECRET_LATITUDE 0.0
#define SECRET_LONGITUDE 0.0
```

## Configuration

A few constants near the top of the sketch control behavior and are worth knowing about:

| Constant | Purpose |
|---|---|
| `MAX_BRIGHTNESS` | Backlight brightness when awake (0–255 PWM scale) |
| `SLEEP_TIMEOUT` | Idle time (ms) before the screen starts fading to black |
| `FADE_UP_INTERVAL` / `FADE_UP_STEP` | Wake fade speed (fast) |
| `FADE_DOWN_INTERVAL` / `FADE_DOWN_STEP` | Sleep fade speed (slow, gradual) |
| `MORNING_START_HOUR` / `MORNING_END_HOUR` | Weather display window (24-hour format) |
| `TAP_OVERRIDE_DURATION` | How long a tap shows the time during the weather window before reverting |
| `TIME_SYNC_INTERVAL` | How often to re-sync time from NTP (default: 24 hours) |
| `WEATHER_RETRY_INTERVAL` | How often to retry a failed weather fetch |

For testing time-dependent behavior (like the morning window) without waiting for the actual clock, uncomment `#define DEBUG_TIME_OVERRIDE` near the top of the sketch and set a fake starting hour/minute — this makes the display clock advance from that point using the board's own elapsed runtime, so you can watch it cross any time boundary in seconds rather than waiting in real time.
**Remember to comment this back out before normal use.**

## Known Non-Issues

On boot, you may see a handful of `E (...) gpio: gpio_set_level(227): GPIO output gpio_num error` lines in Serial Monitor.
This comes from the PCA9557 library touching a GPIO the board doesn't wire up, and is confirmed cosmetic — display, touch, WiFi, and time sync all function correctly despite it.

## Roadmap / Ideas

- Fix text zoom/scaling for larger time digits (currently limited to LVGL's built-in 48px font)
- Weather icons instead of text (would need a genuinely open icon set like Meteocons, converted for LVGL — not the OpenWeatherMap-hosted icons referenced in some WMO code gists, which aren't licensed for this kind of reuse)
- Port to an AMOLED display for true "off" pixels (no backlight glow in a dark room) — the LVGL clock logic, time sync, and error handling should carry over largely as-is; only the low-level display driver and pin mapping change