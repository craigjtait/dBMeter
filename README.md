# dBMeter

Near-real-time sound level meter for an **ESP32-S3-DevKitC-1** and a **PCB Artists Regular** I2C MEMS dB module (VERSION **0x31**).

Firmware is **I2C serial bring-up only.** WS2812 LED bar, web UI, and Wi-Fi are stubbed for later.

Flash with **PlatformIO** (`pio run -t upload`) or **Arduino IDE**. Both use the same sketch in [`firmware/dbmeter/`](firmware/dbmeter/).

## Hardware

| Item | Value |
| --- | --- |
| Board | ESP32-S3-DevKitC-1 |
| Module | PCB Artists Regular I2C dB meter, 7-bit address **0x48** |
| Power | **3.3 V only** on the module **3V3** pin |
| I2C | **SDA = GPIO 8**, **SCL = GPIO 9**, **100 kHz** |
| Pull-ups | External **4.7 kΩ** on SDA and SCL to **3.3 V** (required at 100 kHz) |

### Wiring

```
ESP32-S3-DevKitC-1                 PCB Artists Regular (5-pin)
------------------                 ---------------------------
3V3  ----------------------------> 3V3     *** NEVER 5V / VIN ***
GND  ----------------------------> GND
GPIO 8 (SDA) --+----------------> SDA
               |
            4.7 kΩ to 3V3
GPIO 9 (SCL) --+----------------> SCL
               |
            4.7 kΩ to 3V3
INT                                leave open (optional GPIO 10 later)
```

**Do not put 5 V on the module 3V3 pin.** That destroys it. The I2C bus is open-drain and 5 V-tolerant, but module **VDD must stay 3.3 V**. Use the DevKit **3V3** rail, not **5V** / **VBUS**.

Keep the I2C cable short (under ~15 cm). Keep the MEMS port (bottom of the module) clear.

WS2812 (GPIO 21, 5 V strip power, common GND) is **not** part of this firmware.

## Firmware

Arduino sketch: [`firmware/dbmeter/dbmeter.ino`](firmware/dbmeter/dbmeter.ino)

Thin driver from the [Regular register map](https://pcbartists.com/product-documentation/i2c-decibel-meter-programming-manual/):

1. Wait **≥ 5 ms** after power.
2. Read **VERSION 0x00** — expect **0x31**. Any other value (Spectrum `0x32`, Pro `0x3A`, …) prints and **halts**; firmware does not use those maps.
3. Scratch test on **0x05**.
4. **CONTROL** A-weight (`0x02`).
5. **Tavg = 125 ms** — write **0x07** (high `0x00`) then **0x08** (low `0x7D`).
6. Clear min/max. Poll **DECIBEL 0x0A** (integer dB); **skip 255** as invalid.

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

The Arduino sketch is unchanged: [`platformio.ini`](platformio.ini) sets `src_dir = firmware/dbmeter`. PlatformIO is pinned to `espressif32@6.10.0` (Arduino-ESP32 **2.0.17**). Arduino IDE instructions below still use Espressif **3.x**. The sketch builds on both.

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
VERSION=0x31 ID=A1B2C3D4 dB=42 min=35 max=48
VERSION=0x31 ID=A1B2C3D4 dB=43 min=35 max=49
```

Lines with `VERSION`, `ID`, `dB`, `min`, `max` repeat at about **2 Hz**. `ID` is the module’s 32-bit unique ID (registers 0x01–0x04). `dB` is integer A-weighted SPL over the last 125 ms.

A quiet indoor room is often about **30–50 dBA**; talking nearby **50–70**; a clap raises `max`. Values of **255** are dropped and do not print.

| If you see | Likely cause |
| --- | --- |
| `I2C bus error` | Wiring, **5 V on 3V3**, missing **4.7 kΩ** pull-ups, or module not powered |
| `Unexpected VERSION` | Wrong SKU (Spectrum/Pro) — firmware stops on purpose |
| `SCRATCH ... failed` | Bus too fast/long without pull-ups, or a bad connection |
| No serial text | Wrong USB port, baud not 115200, or CDC On Boot mismatch |

## Out of scope (later PRs)

- WS2812B × 12 on **GPIO 21** (not USB 19/20, not onboard RGB 48)
- Local web UI and WebSocket
- Wi-Fi STA with AP fallback (`DbMeter-xxxx`)
