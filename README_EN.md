# OpenCode / DeepSeek Usage Monitor (ESP32-C3 Zero)

English | [简体中文](README.md)

> **Web flasher**: open **<https://c3.xwrt.dev/>** to flash this firmware onto an ESP32-C3 straight from your browser (Chrome / Edge / latest Firefox, Web Serial). The same page also offers the merged firmware download and the wiring diagram — no Python or esptool installation needed. Optionally pre-fill WiFi, account API keys, **OLED I2C address and SDA/SCL pins**, language, LED / screen / display-content / refresh settings while flashing: they are packed locally in the browser, written to the device's `provision` partition, imported into NVS on first boot and erased afterwards, so the device works right after flashing without re-provisioning. OLED defaults are address `0x3C`, SDA=GPIO4, SCL=GPIO5 (VCC→3V3 and GND→GND need no configuration); they can also be changed later on the device LAN page (the device restarts automatically). If the configured address does not respond, the firmware scans the I2C bus on boot (preferring 0x3C/0x3D, range 0x08–0x77), uses the detected address and saves it.

A small ESP-IDF desktop monitor that polls several data sources and shows them on a 0.96" SSD1306 OLED:

- **OpenCode Go subscription** — used percentage and reset countdown for the 5-hour, weekly and monthly quota windows
- **Official DeepSeek API** — account balance (total, granted, topped-up; CNY / USD)

Up to 6 accounts, with automatic page rotation on the OLED (or short-press BOOT to switch manually).
WiFi provisioning is separate from monitor settings: WiFi is configured over a SoftAP portal, while API keys,
language, refresh/rotation intervals and the LED are configured from a LAN web page. Chinese / English UI.

Data sources:

- `GET https://opencode.ai/inference/go/v1/usage` (`Authorization: Bearer <OpenCode personal API key>`)
- `GET https://api.deepseek.com/user/balance` (`Authorization: Bearer <DeepSeek API key>`)

## Hardware

Pinout (same wiring as the Arduino robot-eyes board):

| Peripheral | Pin / address | Notes |
| --- | --- | --- |
| OLED SSD1306 128×64 | I2C: SDA = GPIO4, SCL = GPIO5, address 0x3C | 400 kHz |
| WS2812 RGB LED | GPIO10 | RMT driven, status indicator |
| BOOT button | GPIO9 (active low, internal pull-up) | short press: next page / refresh, hold 3 s: setup mode |
| Touch pads (PCB2, optional) | TP1/left = GPIO0, TP2/right = GPIO1 | Bare copper pads, software RC capacitive sensing; left/right tap page change or refresh, wake from standby |

## OLED display buying guide

This project only uses **0.96-inch, 128×64, SSD1306 controller, 4-pin I2C (IIC)** OLED modules. Check the list below before buying to avoid incompatible or non-working parts:

| Item | Requirement | Notes / pitfalls |
| --- | --- | --- |
| Size / resolution | 0.96", 128×64 | Do not buy 0.91" 128×32 (different resolution), 1.3" SH1106 (different controller/offset) or other sizes such as 1.54"; typical 0.96" module PCB is about 27.3×27.8 mm |
| Controller | SSD1306 | Confirm **SSD1306** on the listing or module back; SH1106 / SSD1309 and similar are not compatible with the firmware's default init |
| Interface / pins | 4-pin I2C (IIC), 2.54 mm header | Do not buy 7-pin SPI modules (different pinout, not supported); 6-pin modules are not the 4P direct-plug interface |
| Supply | 3.3V capable | Modules rated 3.3–5V normally work at 3V3; this project ties VCC to 3V3, never feed 5V into signal pins, and never reverse polarity |
| I2C address | 0x3C (or configurable) | Most modules are 0x3C, some are 0x3D (back resistor/jumper); the device LAN page and flash-time provision form can change the OLED address (0x08–0x77). If unsure, leave the default: when the configured address does not respond, boot auto-scans the bus and saves the detected address |
| Pin order | Follow the module silkscreen | Common orders are `GND / VCC / SCL / SDA` and `VCC / GND / SCL / SDA` — **never plug in by wire colour or memory**. Match module silkscreen to adapter J3 pin 1. PCB1 J3 is GND/VCC/SCL/SDA; PCB2 mounts the OLED rotated 180°, so its J3 silkscreen reads SDA/SCL/VCC/GND left to right while the module's own order still follows its silkscreen |
| I2C pull-ups | Onboard 4.7k–10k typically | Most modules include pull-ups from SDA/SCL to VCC; if the display stays dark or your module lacks them, add 4.7 kΩ from SDA and SCL to 3V3; keep I2C wires ≤ 20 cm |
| Header / mounting | 2.54 mm 4P straight header | Solder the header on the OLED back facing the socket; on PCB2 the vertical screen rises about 27.8 mm above the board — check enclosure/desk clearance and the 90° right-angle socket height; pre-soldered modules need the right pin direction/length |
| Colour | Monochrome white/blue or yellow/blue | Any SSD1306 128×64 4P I2C module works; yellow/blue modules just have a split colour zone and do not change displayed content; high-contrast white/blue is recommended |

> PCB2 touch pads use GPIO0/GPIO1; if you customise OLED SDA/SCL on the device page or flash-time settings, **do not move I2C to GPIO0/GPIO1** (it conflicts with the touch pads), and avoid BOOT=GPIO9 and onboard LED=GPIO10. OLED modules normally include I2C pull-ups; add 4.7 kΩ yourself if yours does not.

## Features

- **Title strip and usage on the same screen**: an 8px top strip shows the account name (left) and page index
  `2/4` (right, multi-account only); the usage data sits directly below, with no separate title transition page.
  The strip is kept on account error pages too.
- **OpenCode Go page**: title strip + three meter bars `5h / Week / Month` (Chinese 16×16, English `5H/WEEK/MONTH`),
  12px percentage, 8px reset countdown (`2h15m`, `3d4h`, `12d0h`); 3px bar (1px outline + 1px fill).
- **Limit reached page**: when any OpenCode window is exhausted (`status = rate-limited` or percentage ≥ 100%),
  the meters are replaced by `LIMITED / 已限流` + a large 16px reset countdown + `TO RESET / 后重置`.
  The countdown uses the **latest** reset time among all exhausted windows (i.e. when quota is usable again);
  it shows `--` until NTP time sync has completed.
- **DeepSeek page**: title strip + large 16px total balance (8px currency CNY/USD on the right), followed by
  `GRANT / TOPUP` (Chinese `赠金 / 充值`) rows; `UNAVAILABLE` when the balance cannot be used.
- **Overview page (OVERVIEW)**: the first page when there are ≥ 2 accounts — one row per account (name + highest
  percentage / DeepSeek balance; errors show `401`/`403`/`429`/`NET`/`ERR`, unavailable balance shows `N/A`);
  up to 6 accounts on one screen.
- **Trend page (one per account)**: title strip + 26px sparkline chart (last 36 fetches; fixed 0–100% scale for
  OpenCode, auto-scaled for DeepSeek) + 12px current value + a **depletion prediction** in mixed 8/16px text:
  - OpenCode: extrapolates from the recent sample rate; if 100% would be reached before quota reset it shows
    `FULL IN 2h15m` (`2h15m后耗尽`), otherwise `OK BEFORE RESET` (`不会耗尽`); when exhausted it shows
    `RESETS IN 3d4h` (`3d4h后重置`); with too few samples it shows `--`;
  - DeepSeek: extrapolates from the balance drop rate — `EMPTY IN 50m0s` (`50m0s后耗尽`), `STABLE` (`不会耗尽`)
    when not decreasing, `UNAVAILABLE` (`不可用`) when unusable, `--` with too few samples. Prediction needs at
    least 2 samples spanning ≥ 60 seconds with a synced clock.
- **Display content is web-configurable**: see the "Display content" switches — overview page, trend page, each
  OpenCode meter row (shown/hidden independently; rows are vertically centred when fewer are enabled) and the
  DeepSeek granted/topped-up rows can all be toggled.
- **Touch pad interaction (PCB2 touch panel)**: **TP1 (left, GPIO0)** tap = previous page; **TP2 (right, GPIO1)** tap = next page. In multi-page mode auto-rotation pauses for 30 s. With only one page, tapping either pad refreshes immediately; touching both pads together also triggers an immediate refresh. In standby or screen-off mode a touch only wakes the display (no page change). Detection uses software RC charge-time sensing (ESP32-C3 has no hardware touch peripheral) with no extra components; sensitivity/delta threshold is in `main/touch.c`.
- **Multiple accounts & rotation**: 
  - page table: `overview page (with ≥ 2 accounts, when enabled)` + per account `usage page` +
    `trend page (when enabled)`; auto-switching every "OLED rotation interval" (default 10 s, 5–120 s);
  - page changes use a **horizontal slide animation** (~6 frames / 250 ms: the old page slides out left while the
    new page enters from the right starting with its left edge; composed from a framebuffer + off-screen buffer and
    flushed to I2C frame by frame);
  - short-press BOOT: switch to the next page immediately (with slide animation) and **pause auto rotation**;
    auto rotation resumes 30 seconds after the last press;
  - hold BOOT for 3 seconds: enter WiFi setup mode.
- **Standby display (clock / mascot face) + screen off** (idle time since the last button press, web configurable):
  - after the "standby after" timeout (default 30 s, 0 = off) the OLED enters standby and shows one of:
    - **Clock only**: date + weekday, a 24px `HH:MM` time, a divider and a one-line summary of the most critical
      account (`GO MAIN 78%`, `DEEPSEEK 110.00`, `NO WIFI`, `NO DATA`); timezone configurable (UTC -12..14, default +8);
    - **Mascot face only**: a full-screen 128×64 Mochi-style animated face (own renderer, no RoboEyes library) at
      ~12 fps with 7 expressions (including standalone rotating “racing”) plus lively random variations (cat mouth, tongue out, heart/star eyes, blush, floating hearts & stars, steam puffs, tears, question mark, sleep bubble…). Entering standby picks an initial expression from the device state; when several are enabled the face cycles through them every rotation interval (happy → racing → curious → worried → stressed → dizzy → sleepy):
      - `happy` (all good): blinking, wandering pupils, random `^_^` eyes / wink + cat mouth / open-mouth bounce + sparkles / heart eyes + floating hearts / star eyes / tongue out, plus an occasional **racing pose** (goggles, speed lines, chequered flag, bouncing “GO!”);
      - `curious/idle` (no data): wandering pupils, occasional small "o" mouth;
      - `worried` (≥ 75% or balance ≤ 10, or some account error): worried brows, frown, dripping sweat drop, shiver;
      - `stressed` (≥ 90% / rate-limited / balance unavailable): angry brows, squinting or `><` eyes, shaking;
      - `dizzy` (all requests failing): `><` eyes, wavy mouth, wobble;
      - `sleepy` (offline): closed arcs, floating `z`s;
    - **Rotate clock & face** (default): alternates between clock and face every "OLED rotation interval" with the
      slide animation;
  - after the "screen off" timeout (default 0 = never, up to 3600 s) the panel is turned off via SSD1306 `0xAE` plus charge-pump off (`0x8D 0x10`)
    (wake restores `0x8D 0x14` + `0xAF`) and drawing stops (data keeps refreshing in the background);
  - any BOOT press or saving the web config wakes the screen and resets the idle timer (the wake press does not
    switch pages or standby items);
  - screen contrast is adjustable on the web page (slider 20–255, default 207, applied immediately).
- **Main display mode (web-configurable)**: default `Usage pages`; optionally `Clock only` or `Mascot face only`, in which the OLED always shows that content instead of usage pages, with no auto page rotation and no standby display switching. Background fetching, LED, screen-off timeout and BOOT long-press provisioning keep working; short-press BOOT or touch only wakes / refreshes and never changes page.
- **Onboard LED (WS2812) controllable from the web page**, five modes (persisted in NVS, applied immediately):
  - `Status indicator (default)`: breathing LED — blue = fetching, purple = setup mode, green = all good,
    yellow = any OpenCode window ≥ 75% or DeepSeek balance ≤ 10, red = ≥ 90% / rate-limited / balance
    unavailable / request error / network down
  - `Off`: always dark (also stays dark during setup / boot connection)
  - `Steady red` / `Steady green`: pure red (255,0,0) / pure green (0,255,0), scaled by the brightness slider (5–100%)
  - `Multi-colour blink`: 6 colours (red/orange/yellow/green/blue/purple) switching every 260 ms with
    alternating bright/dim frames, scaled by the brightness slider
- **Status screens** (OLED): connecting, connected (shows the device IP for 2.5 s), setup mode (hotspot
  name/password/192.168.4.1), `NO KEY` (shows the device IP when no account is configured), `NO WIFI`,
  `BAD KEY 401`, `NO SUB 403`, `TOO FAST 429`, `HTTP ERR`, `NET FAIL`, `DATA ERR`.
- **Provisioning separated from monitor settings**:
  - **Setup mode (WiFi only)**: on first boot (no config) or after holding BOOT for 3 s, the device opens the
    hotspot `OpenCode-Mon-XXX` (fixed prefix `OpenCode-Mon-` + 3 random hex characters, regenerated each time the
    portal starts and shown on the OLED; password `12345678`) with a captive-portal DNS. Opening `192.168.4.1` only
    configures WiFi; the device restarts and joins the network after saving. Setup mode restarts automatically after 10 idle minutes.
  - **LAN settings page**: once online, open the device IP in a browser (the OLED shows it for 2.5 s after boot).
    The page contains live status cards for every account plus monitor settings:
    - account list: up to 6 entries, each with type **OpenCode Go subscription / DeepSeek balance**, a custom
      display name, an API key (saved keys are only shown as a masked hint; leave blank to keep the existing key),
      and delete; accounts can be added
    - OLED rotation interval (5–120 s, default 10 s)
    - data refresh interval (15–3600 s, default 60 s)
    - UI language (Chinese / English); switching reloads the page in the new language immediately
    - onboard LED: mode (status / off / steady red / steady green / multi-colour blink) and brightness
    - screen: OLED I2C address and SDA/SCL pins (defaults 0x3C/GPIO4/GPIO5, restart required after change),
      contrast (20–255), flip display 180°, main display (usage pages / clock only / mascot face only),
      standby after (0–3600 s), standby display (clock / mascot face / rotate both),
      screen-off timeout (0–3600 s), timezone (UTC -12..14)
    - **Standby expressions (multi-select + rotation)**: happy / racing / curious-idle / worried / stressed / dizzy /
      sleepy can each be toggled; in standby the face cycles through the enabled expressions every rotation
      interval (order: happy → racing → curious → worried → stressed → dizzy → sleepy; current state picks the
      initial expression; a single enabled expression stays fixed). Racing rotates as a standalone expression and
      also appears as an occasional easter egg inside the happy mood; at least one must stay enabled (configurable
      on the LAN page and while flashing)
    - display content: overview / trend page / OpenCode 5-hour, weekly, monthly rows /
      DeepSeek granted-top-up split (checkboxes; at least one OpenCode meter row stays enabled)
    - **OTA firmware updates**: checks the stable `manifest.json` automatically once a day (OTA uses the app-only `ota_file`/`ota_size`/`ota_sha256`; web flashing uses the merged `file`/`size`/`sha256`); when a newer stable release exists the OLED shows an update notice (new version + released N days ago) and the device web page (System & backup) offers check/install; downloads over HTTPS to the spare OTA partition, verifies size and SHA-256, switches the boot partition and reboots with rollback protection. **Only stable firmware is offered via OTA**; test builds are manual website/USB flashing only — a test build with a lower version than stable (or a `-test` suffix of the same version) can still OTA to stable
    - **Configuration backup/restore**: export/import a JSON backup on the device web page (WiFi password and API keys are never included; on import accounts reuse existing keys by matching type/name or same index/type, unmatched accounts keep an empty key placeholder; OLED changes restart the device)
    - **Chip temperature & chart**: the internal sensor updates every 5 s; `/status` reports `temp_c` and `temp_history` (60 points over the last 5 minutes); the device web page uses a responsive tab layout (Status / Accounts / Display / System & backup; two-column cards on desktop) and the Status tab shows a live temperature chart with min/max values (marked high at ≥70°C)
    - saving requires **no restart**: the settings are written to NVS and the main loop immediately refetches
      all accounts and refreshes the OLED
- **OTA partitions**: `partitions.csv` uses dual OTA app partitions (`ota_0`/`ota_1`, 1.5MB each) + `otadata`; enabling this on an existing board needs one full website/USB flash with the new partition table, after which online OTA updates and boot rollback work.
- **NVS persistence**: WiFi, account list (type/name/key), refresh interval, rotation interval, language, LED,
  OLED address/pins, screen & display content, standby expressions, etc. (stored in plain text — do not use on
  shared devices). A legacy single-key config is migrated into the first OpenCode account automatically. See the
  configuration reference below for all options, defaults and how they apply.

## Build and flash

**Flash online (recommended)**: <https://c3.xwrt.dev/> — flash the merged firmware from your browser over Web Serial (Chrome / Edge / latest Firefox). "Provision settings while flashing" lets you optionally pre-fill WiFi, account API keys and device settings (written locally to the `provision` partition, imported on first boot, never sent to any server). The same page also offers the merged `.bin` download and the Waveshare ESP32-C3-Zero wiring diagram.

**Build and flash locally**: requirements ESP-IDF v5.5.x.

```bash
source <ESP-IDF directory>/export.sh

idf.py set-target esp32c3      # first time; generates sdkconfig from sdkconfig.defaults
idf.py build

# with the board connected (ESP32-C3 native USB serial):
idf.py -p /dev/cu.usbmodem* flash monitor
```

Output: `build/esp32-quota-monitor.bin` (~1.07 MB; app partition is 1500 KB, ~30% free); `idf.py merge-bin` produces `build/merged-binary.bin` (~1.13 MB) for web flashing.

Key `sdkconfig.defaults` options: 4MB flash, USB-Serial-JTAG console, 12 KB main task stack,
full certificate bundle (HTTPS), SNTP (2 servers: primary/backup), size optimization; network fetching runs in a dedicated
12 KB fetch task (TLS handshake happens there) so the OLED, BOOT button and LED stay responsive.

## Usage

1. After flashing, if no WiFi is configured the OLED shows setup mode and opens the hotspot `OpenCode-Mon-XXX`
   (random suffix shown on the OLED, password `12345678`).
2. Connect a phone / computer to that hotspot and open `http://192.168.4.1`, pick a WiFi network, enter the
   password and click "Save & connect".
3. The device restarts and joins the network; the OLED first shows `ONLINE` and its LAN IP for 2.5 s. With no
   accounts configured it keeps showing `NO KEY` and the IP.
4. Open `http://<device-ip>` in a browser and add entries under "Data source accounts":
   - `OpenCode Go subscription`: paste a personal API key from the OpenCode Console (`oc_sk_...`, must be covered
     by the Go subscription)
   - `DeepSeek balance`: paste a DeepSeek platform API key (`sk-...`)
   Add more accounts as needed, adjust rotation/refresh intervals and language, then click "Save & apply now".
5. The device immediately fetches all accounts and starts rotating (page 1 is the overview, followed by a usage
   page and a trend page per account; every page shows the account name and page index in its top strip, and page
   changes use the slide animation). Short-press BOOT or tap the left/right touch pads (PCB2) to switch pages manually
   (auto rotation pauses and resumes 30 s after the last action); hold BOOT for 3 s to re-enter WiFi setup. After 30 s
   without input the OLED enters standby display (clock / mascot face / both rotating, selectable on the web page);
   press BOOT or touch a pad to wake.

## Configuration reference

All settings are stored in the device NVS (plain text — do not use on shared devices). Apart from WiFi, everything can be changed both on the device LAN web page and — for a fresh flash — through the web flasher's “Provision settings while flashing” form (`provision` partition, imported into NVS on first boot and erased on success; if the NVS save fails the partition is kept for a retry on the next boot; empty/unchecked fields use defaults or keep current settings). The setup hotspot page only configures WiFi.

| Setting | Default / range | LAN web page | Flash-time provisioning |
| --- | --- | --- | --- |
| WiFi SSID / password | none (empty → setup hotspot) | setup page only | ✅ |
| Accounts (OpenCode Go / DeepSeek balance, up to 6) | none | ✅ (blank key keeps existing) | ✅ |
| UI language | Chinese (`zh` / `en`) | ✅ | ✅ |
| Data refresh interval | 60 s (15–3600) | ✅ | ✅ |
| OLED rotation interval | 10 s (5–120) | ✅ | ✅ |
| OLED I2C address | `0x3C` (`0x08–0x77`) | ✅ (auto restart) | ✅ |
| OLED SDA / SCL pins | GPIO4 / GPIO5 (GPIO2–8 or GPIO20–21; GPIO0/1/9/10 reserved for touch/BOOT/LED; SDA≠SCL; VCC=3V3, GND=GND fixed) | ✅ (auto restart) | ✅ |
| Screen contrast | 207 (20–255) | ✅ | ✅ |
| Display flip 180° | off (`normal` / `flip`) | ✅ (applied immediately) | ✅ |
| Standby after (idle) | 30 s (0 = disable, max 3600) | ✅ | ✅ |
| Main display | usage pages (`usage` / `clock` / `face`) | ✅ | ✅ |
| Standby display | rotate clock & face (`clock` / `face` / `both`) | ✅ | ✅ |
| Screen off after | 0 (0 = never, max 3600) | ✅ | ✅ |
| Clock timezone | +8 (-12..+14) | ✅ | ✅ |
| Standby expressions (multi-select, ≥ 1) | all 7 enabled: happy / racing / curious-idle / worried / stressed / dizzy / sleepy | ✅ | ✅ |
| Display content (OLED pages & fields) | all enabled: overview / trend / OpenCode 5h·weekly·monthly / DeepSeek granted-topup split (keep ≥ 1 OpenCode window) | ✅ | ✅ |
| Onboard LED mode | status indicator (off / steady red / steady green / multi-colour blink) | ✅ | ✅ |
| Onboard LED brightness | 50% (5–100, applies to solid/rainbow) | ✅ | ✅ |

Notes: LAN page changes apply immediately (OLED address/pin changes reboot the device). Flash-time settings are written to the `provision` partition, imported into NVS on first boot and the partition is erased (kept only when the NVS save fails, so the import retries on the next boot). A legacy single API key is migrated into the first OpenCode account automatically.

## Project layout

```
main/
  main.c            entry point, WiFi connect, provisioning, button, LED modes (status/off/red/green/rainbow),
                    page table and rotation (with slide animation), history samples and prediction,
                    standby clock / screen off, dedicated fetch task (per-account fetch, UI never blocked)
  config.h          pins, AP, endpoints, defaults and limits
  settings.c/.h     NVS settings (ssid/pass/refresh/rotate/lang/led/screen + up to 6 accounts)
  display.c/.h      SSD1306 I2C driver (incl. panel power/contrast), framebuffer/off-screen buffer,
                    slide animation, monospaced ASCII 8×8 / 12px (1.5×) and CJK 16×16 drawing
  fonts_data.c/.h   generated monospaced font data (8×8 ASCII cells + 48 CJK glyphs 16×16 with a 1px safe margin)
  led.c/.h          WS2812 (RMT copy encoder)
  usage.c/.h        shared HTTPS GET + cJSON: OpenCode Go usage, DeepSeek balance (called by the fetch task)
  ui.c/.h           OLED screens: title strip, overview page, OpenCode page, limit page, DeepSeek page,
                    trend page (sparkline + prediction), standby clock, error page, message pages, setup page
  face.c/.h         procedural standby mascot face renderer (7 expressions incl. racing + random variations, 128×64 1bpp, no third-party lib)
  touch.c/.h        software RC capacitive touch pad sensing (GPIO0/GPIO1, PCB2 TP1/TP2)
  provision.c/.h    flash-time config import: reads the `provision` partition (magic `OCPV` + JSON + CRC32),
                    stores it in NVS and erases the partition
  web.c/.h          HTTP server (/ , /status, /scan, /save), captive DNS, per-account result cache
  www/portal_zh.html / portal_en.html  provisioning page (WiFi only, served at / in AP mode)
  www/index_zh.html  / index_en.html   monitor settings page (multi-account status + account editor + LED /
                    rotation / refresh / language settings)
  The four pages above are embedded via EMBED_TXTFILES
tools/
  gen_fonts.py      regenerates main/fonts_data.c (needs pillow and a CJK TTF/TTC)
  font8x8_basic.h   public-domain 8×8 ASCII font source
sdkconfig.defaults  default build configuration
partitions.csv      custom partition table (nvs / phy_init / ota_0 1.5MB / ota_1 1.5MB / otadata 8KB / provision 8KB @ 0x312000)
```

### Regenerating the CJK font

Only the Chinese characters used by the UI are embedded (时本周月配置模式连接网络中等待密钥无效需要订阅请求过快服务错误数据已限流赠金充值后重耗尽不会可用…).
To add new Chinese text, append the new characters to `CJK_CHARS` in `tools/gen_fonts.py` and run:

```bash
python3 -m venv /tmp/fontgen && /tmp/fontgen/bin/pip install pillow
/tmp/fontgen/bin/python tools/gen_fonts.py      # uses STHeiti Medium by default; a font path can be passed
```

## Web / HTTP API (also usable from scripts)

- `GET /`: provisioning page in AP mode, monitor settings page in STA mode (`?lang=en` / `?lang=zh` selects the page language)
- `GET /status`: device state, account list and latest result for each account as JSON
- `GET /scan`: triggers a WiFi scan, returns `{"networks":[{"ssid","rssi","secure"}]}`
- `GET /backup`: exports a configuration backup JSON (`format: "ocmon-backup"`, `version: 1`, including screen/LED/display settings and account types/names; **no WiFi password or API keys**, only `has_key`); LAN mode only
- `POST /restore`: imports a `/backup` file (no credentials): accounts reuse existing keys by matching type/name (or same index/type); unmatched accounts keep an empty key placeholder for later entry; OLED address/pin changes restart automatically; LAN mode only
- `POST /ota/check` / `POST /ota/install`: trigger a stable update check / download and install OTA (LAN mode only; progress in `/status.ota`)
- `POST /save`:
  - AP mode (`application/x-www-form-urlencoded` form): `ssid, pass` → saves WiFi and restarts after ~1.2 s
  - STA mode (JSON): saved and applied immediately, no restart

**STA mode `POST /save` request example**

```json
{
  "refresh": 60,
  "rotate": 10,
  "lang": "zh",
  "led": { "mode": "green", "brightness": 50 },
  "oled": { "addr": 60, "sda": 4, "scl": 5 },
  "face": { "idle": true, "happy": true, "worried": true, "stressed": true, "dizzy": true, "sleepy": true, "racing": true },
  "screen": { "contrast": 207, "flip": false, "mode": "usage", "clock": 30, "standby": "both", "off": 0, "tz": 8 },
  "display": { "overview": true, "trend": true,
               "rolling": true, "weekly": true, "monthly": true, "ds_breakdown": true },
  "accounts": [
    { "type": "opencode", "name": "Go Main", "key": "", "old": 0 },
    { "type": "deepseek", "name": "DeepSeek", "key": "sk-...", "old": null }
  ]
}
```

`old` is the index of the account in the stored config: when `key` is empty and `old` is valid, the existing key
is kept (the page never receives plaintext keys). When `old` is `null`, `key` is required, otherwise the entry is
ignored. Up to 6 accounts; names keep printable ASCII characters only.
`led.mode` is one of `status` / `off` / `red` / `green` / `rainbow`; `brightness` is 5–100.
`oled`: `addr` is the 7-bit I2C address (0x08–0x77, default 60 = 0x3C), `sda`/`scl` are GPIO pins
(GPIO2–8 or GPIO20–21, defaults 4/5, SDA≠SCL; GPIO0/1/9/10 are reserved; invalid values are ignored).
`face`: seven booleans (`idle/happy/worried/stressed/dizzy/sleepy/racing`), at least one required; `racing` is
both a standalone rotating expression and an occasional easter egg inside the happy mood.
`screen`: `contrast` 20–255, `flip` rotates the display 180° (boolean, default false), `mode` is the main display (`usage` / `clock` / `face`, default `usage`), `clock` is the standby timeout in seconds (0–3600, 0 disables standby), `standby` is
`clock` / `face` / `both`, `off` is the screen-off timeout (0–3600 s, 0 = never), `tz` is the UTC offset hours (-12..14).
`display`: boolean switches for OLED pages and fields; if `rolling/weekly/monthly` are all false, `rolling` is forced on.
Changing only the LED, screen, display or language does not reset fetched account data (no extra requests are
triggered); saving from the web page wakes the screen and resets the idle timer.

**`GET /status` response example**

```json
{
  "mode": "sta", "ip": "192.168.1.42", "connected": true, "lang": "zh",
  "refresh": 60, "rotate": 10, "ssid": "MyHomeWiFi", "has_pass": true, "fw": "1.5.2", "temp_c": 42.3,
  "led": { "mode": "red", "brightness": 50 },
  "oled": { "addr": 60, "sda": 4, "scl": 5 },
  "face": { "idle": true, "happy": true, "worried": true, "stressed": true, "dizzy": true, "sleepy": true, "racing": true },
  "screen": { "contrast": 207, "flip": false, "mode": "usage", "clock": 30, "standby": "both", "off": 0, "tz": 8 },
  "display": { "overview": true, "trend": true,
               "rolling": true, "weekly": true, "monthly": true, "ds_breakdown": true },
  "accounts": [
    { "type": "opencode", "name": "Go Main", "key_hint": "oc_sk_1...cd34",
      "state": { "err": 0, "http": 200, "age": 12,
                 "rolling": { "percent": 30, "limited": false, "reset_in": 8100 },
                 "weekly":  { "percent": 100, "limited": true, "reset_in": 280000 },
                 "monthly": { "percent": 78, "limited": false, "reset_in": 1036800 } } },
    { "type": "deepseek", "name": "DeepSeek", "key_hint": "sk-abc...9xyz",
      "state": { "err": 0, "http": 200, "age": 8, "available": true,
                 "currency": "CNY", "total": 110.0, "granted": 10.0, "topped_up": 100.0 } }
  ]
}
```

`state.err`: `-1` no data yet, `0` ok, `1` network failure, `2` 401, `3` 403, `4` 429, `5` other HTTP, `6` parse error.

## Notes and limitations

- The OpenCode endpoint only covers **Go subscription** usage; the key must be covered by a Go subscription
  (personal key or service account key; Go Teams requires a member's personal key). Regular Zen / Console
  balance is not part of this endpoint.
- The DeepSeek balance API returns a `balance_infos` array; when both CNY and USD entries exist, the page / OLED
  prefers the CNY entry.
- Without SNTP time sync (e.g. right after boot before NTP completes), reset countdowns show `--`; percentages
  still work.
- Accounts are fetched one by one in a dedicated fetch task (one HTTPS request per account per refresh cycle; TLS never blocks the UI loop); a failing account is retried
  after 15 seconds without blocking the others.
- Configuration (including API keys) is stored in plain text in device NVS; the web configuration is plain HTTP —
  use it only on a trusted LAN.
- Only one WiFi network is remembered (use BOOT setup or flash-time provisioning to change it); the OLED embeds a fixed Chinese glyph subset, so use English / digits for
  account names.
- Trend history lives in RAM only (36 samples per account, cleared on reboot); predictions are linear
  extrapolations for reference only.
