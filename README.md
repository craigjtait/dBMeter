# dBMeter

Near-real-time sound level meter for an **ESP32-S3-DevKitC-1** and a **PCB Artists Regular** I2C MEMS dB module (VERSION **0x31**).

Firmware reads calibrated dB over I2C, prints it on serial, drives a **WS2812B bar** from the same samples, shows SSID / IP / live dB on a **2.42" SSD1309 OLED** when present, and serves a local web page that streams those readings over WebSocket. **STA with AP fallback.**

Flash with **PlatformIO** (`pio run -t upload`) or **Arduino IDE**. Both use the same sketch in [`firmware/dbmeter/`](firmware/dbmeter/).

## Hardware

| Item | Value |
| --- | --- |
| Board | ESP32-S3-DevKitC-1 |
| Module | PCB Artists Regular I2C dB meter, 7-bit address **0x48** |
| Power | **3.3 V only** on the module **3V3** pin |
| I2C | **SDA = GPIO 8**, **SCL = GPIO 9**, **100 kHz** (shared by the dB meter and the OLED) |
| Pull-ups | External **4.7 kΩ** on SDA and SCL to **3.3 V** (required at 100 kHz) |
| OLED | **AITRIP 2.42"** **SSD1309 128×64** I2C (`2.42OLED-IIC VER:1.1`), 7-bit address **0x3C** (probe **0x3D** if 0x3C NACKs). Same SDA/SCL as the meter. Power from **3.3 V** |
| WS2812B | **DIN = GPIO 10** via **SN74AHCT125** (3.3 V → 5 V). Same header as SDA/SCL. Default **N = 12**. Separate **5 V / 4 A** strip supply, common GND |
| LED count | Compile-time `WS2812_LED_COUNT` (default **12**; set to **28** for a longer bar) |

### Wiring

```
ESP32-S3-DevKitC-1                 PCB Artists Regular (5-pin)
------------------                 ---------------------------
3V3  ----------------------------> 3V3     *** NEVER 5V / VIN ***
GND  ----------------------------> GND
GPIO 8 (SDA) --+----------------> SDA
               |
            4.7 kΩ to 3.3 V
GPIO 9 (SCL) --+----------------> SCL
               |
            4.7 kΩ to 3.3 V
INT                                leave open (not GPIO 10 — that pin is WS2812 DIN)

ESP32-S3-DevKitC-1                 AITRIP 2.42" SSD1309 (4-pin I2C)
------------------                 --------------------------------
3V3  ----------------------------> VCC     *** 3.3 V, not 5 V ***
GND  ----------------------------> GND
GPIO 8 (SDA) --+----------------> SDA     shared with meter @ 0x48
GPIO 9 (SCL) --+----------------> SCL     OLED @ 0x3C (0x3D fallback)
               |
            4.7 kΩ to 3.3 V (existing; some OLED boards add onboard 4.7 kΩ)

Silkscreen **2.42OLED-IIC VER:1.1**. Pin order is often **GND, VCC, SCL,
SDA** — match the silkscreen (do not assume VCC is pin 1). The board
may print **0x78**; that is the 8-bit write address. Firmware uses
7-bit **0x3C**.

ESP32-S3-DevKitC-1                 WS2812B strip (5 V)
------------------                 -------------------
GPIO 10 --> SN74AHCT125 --> DIN
GND  ----------------------------> GND  (common with MCU)
                                   5 V from the **separate 4 A supply**, not the 3.3 V rail
```

**Do not put 5 V on the dB module 3V3 pin or the OLED VCC pin.** 5 V on the meter 3V3 pin destroys it. ESP32-S3 GPIOs are **not 5 V-tolerant**; OLED onboard pull-ups go to VCC, so OLED **VCC must be 3.3 V** or SDA/SCL sit at 5 V. Use the DevKit **3V3** rail, not **5V** / **VBUS**.

Keep the I2C cable short (under ~15 cm). Keep the MEMS port (bottom of the module) clear.

Power the strip from the **separate 5 V / 4 A** supply. Share **GND** with the ESP32. Do not power the strip from the MCU 3.3 V pin. Data is GPIO **10** only (same header as SDA=8 / SCL=9; not USB 19/20, not onboard RGB 48, not GPIO 21 on the opposite header).

The OLED shares **GPIO 8 / 9** with the meter (addresses 0x3C vs 0x48). Left-header GPIOs 7, 11–14, and 15–18 stay free. No second I2C bus.

### OLED (SSID, IP, live dB)

When the panel ACKs at **0x3C** (or **0x3D**), firmware inits it as **SSD1309 / CH1116-class 128×64**: unlock `0xFD 0x12`, multiplex 64, COM 0x12, clock `0xA0`, **contrast `0xFF`**, charge pump `0x8D 0x14`, DC-DC/IREF `0xAD 0x8B`, GPIO high `0xDC 0x03`, then **display ON** `0xAF` and a **~400 ms** settle. Analog timings also include 5V/EXTERNALVCC precharge `0xD9 0x22` and VCOMH `0xDB 0x40` — that is **software only**; OLED **VCC stays 3.3 V**. No window commands `0x20`/`0x21`/`0x22`. Writes use **page addressing** (`0xB0` + column). On boot the glass should flash white through `0xA5` (remap `0xA1`/`0xC8` then `0xA0`/`0xC0`), invert `0xA7`+`0xA5`, and all-FF RAM, then the UI (`0xA4`, `0xA6`, `0xA1`/`0xC8`). The top of the panel shows the **established STA SSID** (sanitized printable ASCII, truncated to 16 characters; CR/LF stripped) and the **STA IP**, or the AP SSID and **192.168.10.1** if STA is not connected, in a **thin proportional Inter Regular 10 px** face (8× antialiased, high 1-bit threshold — not 5×7/8×8 block). The rest of the 128×64 screen is the live integer dBA in **Inter Bold 32 px** (unchanged), with a small **dBA** label. The firmware never sends a password to the display or to serial. A panel that ACKs is not abandoned: init commands are sent one at a time and a NACK on one opcode does not skip the rest.

### OLED still black after all-pixels-on

`0xA5` ignores GDDRAM. If serial prints the all-pixels-on lines and the glass stays **fully black**, analog/VCC is off — firmware cannot create the ~12 V panel rail.

**Do not** feed **5 V** into OLED **VCC** on this bus. 4-pin modules pull SDA/SCL up to VCC; 5 V there would overvoltage the **ESP32-S3** (not 5 V-tolerant) and the **3.3 V meter**. Keep OLED VCC on DevKit **3V3**. Listings that say “3.3 V/5 V” are about the module alone, not this shared bus.

Bench checks:

1. **VCC pin voltage** — meter OLED **VCC** to OLED **GND**. Expect **~3.3 V**. 0 V means a bad crimp or the wrong pin. ~5 V means it is on the 5 V rail — **unplug VCC** and move it to **3V3**.
2. **3.3 V vs 5 V** — OLED VCC must be DevKit **3V3**, not **5V** / **VBUS**. A 2.42" boost that “wants 5 V” is not usable here without a **3.3 V I2C** path (this 4-pin board does not have one).
3. **GND** — OLED GND, ESP32 GND, and meter GND are common. A floating OLED GND can ACK oddly or stay dark.
4. **Polarity** — silkscreen is often **GND, VCC, SCL, SDA**. Do not assume pin 1 is VCC. Swapped VCC/GND can kill the panel. ACK at **0x3C** means SDA/SCL are at least on the bus.
5. **3V3 under load** — a 2.42" panel can draw **20–40 mA** at full white. If 3V3 sags hard, the boost never starts. USB **3V3** should hold; a weak regulator will not.

### If the OLED is absent or init fails

If there is no ACK at **0x3C** or **0x3D**, serial prints `OLED: not found at 0x3C or 0x3D — continuing without display` and **Wi-Fi, HTTP, WebSocket, and the LED bar keep running**. The same is true for init or task failure, or if the panel drops off the bus later.

### LED count (12 default)

Change the compile-time constant. Do not invent a different data pin.

**Arduino IDE:** in [`firmware/dbmeter/pins.h`](firmware/dbmeter/pins.h) the default is `#define WS2812_LED_COUNT 12`. Set it to `28` for a longer bar.

**PlatformIO:** either edit that same `#define`, or add `-DWS2812_LED_COUNT=28` to `build_flags` in [`platformio.ini`](platformio.ini).

The bar maps **30–120 dB** linearly across N LEDs (`round((dB − 30) × N / 90)`). For N = 12 that is 7.5 dB/LED; for N = 28 it is about 3.2 dB/LED. Segment colors match the web UI: green `#3ee07a` for 30–60 dB, yellow `#f0c43a` for 60–90, red `#ff5a4e` for 90–120.

### If the strip is absent or init fails

WS2812 has no presence detect. If RMT init or the LED task fails, serial prints `WS2812: init failed` (or `task failed`) and **Wi-Fi, HTTP, and WebSocket keep running**. If init succeeded but the strip is unplugged, GPIO 10 still sends frames; nothing lights; serial, web UI, and I2C sampling are unchanged.

## Wi-Fi — how to connect

The HTTP UI is on **port 80**. There is no password in git.

### AP (default, no home network configured)

If NVS has no STA SSID (and you have not added `wifi_secrets.h`), the board starts an **open** soft-AP:

| | |
| --- | --- |
| SSID | `DbMeter-xxxx` (`xxxx` = last four hex digits of the Wi-Fi MAC) |
| Password | none (open) |
| URL | **http://192.168.10.1** (`192.168.10.0/24`; not `192.168.4.0/24`, which is already in use on the home LAN) |

1. Join `DbMeter-xxxx` from a phone or laptop.
2. Open **http://192.168.10.1** (some phones need “use network without internet”).
3. Serial prints the exact SSID, for example `Wi-Fi: AP SSID DbMeter-A1B2` then `Wi-Fi: AP IP 192.168.10.1`.

### STA (home Wi-Fi)

If one or more SSIDs are stored in NVS (seeded from `wifi_secrets.h`), the board tries each in list order for 15 s (`Wi-Fi: STA try …`). It joins the **first that connects**, then prints the STA IP and `Wi-Fi: mDNS dbmeter.local`. A network that fails prints `Wi-Fi: STA fail` and the next row is tried. If none connect, it falls back to the AP above.

Set SSIDs and passwords **on the device**, not in the repository:

```bash
cp firmware/dbmeter/wifi_secrets.h.example firmware/dbmeter/wifi_secrets.h
```

Edit `WIFI_STA_LIST` — an array of `{ssid, password}` rows, first-available order, up to 8 used. Keep the trailing comma on each row. Replace the `YOUR_SSID_*` / `YOUR_PASSWORD_*` placeholders; delete unused rows or leave `ssid` as `""` to skip. Then flash. The list is copied into NVS on boot. `wifi_secrets.h` is gitignored — do not commit it.

A later flash **without** `wifi_secrets.h` still uses whatever list is already in NVS. To go back to AP-only, erase flash (`pio run -t erase`) or overwrite NVS with empty secrets (SSID `""`).

## Web UI — what the page shows

Open `/` on the AP or STA address. The page is served from flash (no cloud, no CDN).

| On screen | Meaning |
| --- | --- |
| Large dB number | Integer A-weighted SPL, last 125 ms window (green &lt; 60, amber 60–90, red ≥ 90) |
| Bar | Same mapping as the WS2812 strip: 30–120 dB across `led_n` segments (default 12), green / yellow / red |
| Min / Max | Module min and max since power-up (or min/max clear) |
| Footer | Tavg (125 ms) and weighting (A) |
| LIVE | WebSocket connected; otherwise the page polls `GET /api/level` |

WebSocket **`/ws`** pushes JSON about **10 times per second**:

```json
{"db":42,"min":35,"max":48,"tavg_ms":125,"weight":"A","leds":2,"led_n":12}
```

Fallback (curl / if WS is blocked):

```bash
curl http://192.168.10.1/api/level
```

I2C polling, the LED refresh, and the OLED update run on **core 1** (LED and OLED at lower priority than the sensor; a mutex serializes Wire so the SSD1309 dump cannot interleave with meter reads). Wi-Fi, HTTP, and WebSocket run on **core 0**, so a phone in another room should not stall the sensor or the bar.

## Firmware

Arduino sketch: [`firmware/dbmeter/dbmeter.ino`](firmware/dbmeter/dbmeter.ino)

Thin driver from the [Regular register map](https://pcbartists.com/product-documentation/i2c-decibel-meter-programming-manual/):

1. Wait **≥ 5 ms** after power.
2. Read **VERSION 0x00** — expect **0x31**. Any other value (Spectrum `0x32`, Pro `0x3A`, …) prints and **does not poll**; firmware does not use those maps.
3. Scratch test on **0x05**.
4. **CONTROL** A-weight (`0x02`).
5. **Tavg = 125 ms** — write **0x07** (high `0x00`) then **0x08** (low `0x7D`).
6. Clear min/max. Poll **DECIBEL 0x0A** (integer dB); **skip 255** as invalid.

Wi-Fi still starts if the module is missing so you can confirm the web stack.

## How to flash (PlatformIO)

Install [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation.html) (`pip install platformio`) or the VS Code **PlatformIO IDE** extension. From the **repository root** (where [`platformio.ini`](platformio.ini) lives):

```bash
pio run
pio run -t upload
pio device monitor
```

`pio run` compiles. `pio run -t upload` flashes an **ESP32-S3-DevKitC-1**. `pio device monitor` is the serial monitor at **115200** baud.

Upload and then open the monitor in one step:

```bash
pio run -t upload -t monitor
```

Default env `esp32-s3-devkitc-1` is **USB CDC On Boot** for the native **USB** port. If you use the **UART** USB-serial port instead:

```bash
pio run -e esp32-s3-devkitc-1-uart -t upload
pio device monitor -e esp32-s3-devkitc-1-uart
```

PlatformIO auto-detects the port. To set it yourself:

```bash
pio run -t upload --upload-port PORT
pio device monitor --port PORT
```

Replace `PORT` with `COM3`, `/dev/ttyACM0`, `/dev/cu.usbmodem*`, etc. If the port does not appear, hold **BOOT**, tap **RST**, then upload; tap **RST** after it finishes.

The Arduino sketch is unchanged: [`platformio.ini`](platformio.ini) sets `src_dir = firmware/dbmeter`. PlatformIO is pinned to `espressif32@6.10.0` (Arduino-ESP32 **2.0.17**). Arduino IDE instructions below still use Espressif **3.x**. The sketch builds on both. No extra libraries — HTTP/WebSocket uses the ESP-IDF server built into the Arduino core; the WS2812 path uses the ESP-IDF RMT driver already in that core; the OLED is a thin SSD1309 driver in this repo.

## How to flash (Arduino IDE, Arduino-ESP32 3.x)

1. Install [Arduino IDE 2.x](https://www.arduino.cc/en/software).
2. **File → Preferences → Additional boards manager URLs**, add:

   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`

3. **Boards Manager**: install **esp32 by Espressif Systems**, version **3.x** (not 2.x).
4. **Tools** menu:
   - Board: **ESP32S3 Dev Module**
   - USB CDC On Boot: **Enabled** if you use the native **USB** port; **Disabled** if you use the **UART** USB-serial port
   - Port: the board’s COM / `/dev/ttyACM*` / `/dev/cu.usb*`
   - Upload Speed: 921600 (or 460800 if uploads fail)
5. **File → Open** `firmware/dbmeter/dbmeter.ino`.
6. Click **Upload**. If the port does not appear, hold **BOOT**, tap **RST**, then upload; tap **RST** again after it finishes.

Arduino CLI equivalent:

```bash
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@3.1.1
arduino-cli compile --fqbn esp32:esp32:esp32s3 firmware/dbmeter
arduino-cli upload -p PORT --fqbn esp32:esp32:esp32s3 firmware/dbmeter
```

Replace `PORT` with your serial device. On some DevKitC-1 modules also set `--board-options USBCDCOnBoot=cdc` when flashing via native USB.

## Serial monitor — what to expect

Open the serial monitor at **115200** baud (`pio device monitor`, or Arduino IDE **Tools → Serial Monitor**, newline). Power the board with the module wired as above.

On success you should see something like:

```
DbMeter bring-up (Regular I2C @ 0x48)
I2C 100000 Hz  SDA=GPIO8  SCL=GPIO9
VERSION=0x31 (expected 0x31 Regular MEMS)
Scratch OK
Tavg=125 ms  weight=A
ID=A1B2C3D4
WS2812: GPIO10 N=12 brightness=48/255 (core 1; missing strip is OK)
Wi-Fi: start
Wi-Fi: no STA SSID — starting AP
Wi-Fi: AP SSID DbMeter-A1B2
Wi-Fi: AP IP 192.168.10.1
OLED: SSD1309 128x64 @ 0x3C  SDA=GPIO8 SCL=GPIO9 (page mode; missing panel is OK)
OLED: all-pixels-on A1/C8 (glass should flash white)
OLED: all-pixels-on remap A0/C0
OLED: invert all-pixels-on (A7+A5)
OLED: all-FF RAM (glass should be white)
OLED: analog/VCC if glass stayed black — measure OLED VCC; keep 3.3V (do not put 5V VCC on this shared I2C bus)
HTTP: /  /api/level  /ws  (10 Hz JSON)
VERSION=0x31 ID=A1B2C3D4 dB=42 min=35 max=48
VERSION=0x31 ID=A1B2C3D4 dB=43 min=35 max=49
```

STA success looks like `Wi-Fi: start` then `Wi-Fi: STA try …` for each listed network until one joins, then `Wi-Fi: STA IP …`, `Wi-Fi: mDNS dbmeter.local`. Each miss is `Wi-Fi: STA fail`; if none join, the AP SSID/IP lines above follow.

Lines with `VERSION`, `ID`, `dB`, `min`, `max` still repeat at about **2 Hz**. `ID` is the module’s 32-bit unique ID (registers 0x01–0x04). `dB` is integer A-weighted SPL over the last 125 ms. Serial never prints the STA password.

A quiet indoor room is often about **30–50 dBA**; talking nearby **50–70**; a clap raises `max`. Values of **255** are dropped and do not print.

| If you see | Likely cause |
| --- | --- |
| `I2C bus error` | Wiring, **5 V on 3V3**, missing **4.7 kΩ** pull-ups, or module not powered |
| `Unexpected VERSION` | Wrong SKU (Spectrum/Pro) — firmware does not poll that map |
| `SCRATCH ... failed` | Bus too fast/long without pull-ups, or a bad connection |
| No serial text | Wrong USB port, baud not 115200, or CDC On Boot mismatch |
| `Wi-Fi: STA fail` | Wrong SSID/password, or the AP is out of range |
| `WS2812: init failed` / `task failed` | RMT channel unavailable — web UI and I2C still run; strip stays dark |
| `OLED: not found` / `init failed` / `task failed` | Panel unplugged or wrong address — web UI and LEDs still run |

## Out of scope (later PRs)

- In-page Wi-Fi settings (use `wifi_secrets.h` / NVS for now)
- In-page brightness control (compile-time `WS2812_BRIGHTNESS`, default 48)
