# ESP32 Web Flasher

PlatformIO firmware for an ESP32. The board stores firmware images and flashes them onto other ESP32-family chips through their ROM serial bootloader, the same protocol esptool uses. You control it from a web UI or a small HTTP API, so the PC needs no esptool, drivers or USB connection to the target.

Typical uses: flashing boards in the field or in a production line, and updating devices that are built into an enclosure but have a UART header.

## Features

- Web UI served by the flasher itself. It needs no internet access, so it also works in access point mode.
- Direct flashing: files stream from the browser into the target without being stored, at full flash speed and for any image size.
- Image storage on LittleFS (about 2.3 MB on 4 MB boards, about 6.3 MB on 8 MB boards). You upload once and flash any number of targets.
- Several images per job (bootloader, partition table, boot_app0, application), each at its own offset.
- Chip detection for ESP32, ESP32-S2, S3, C2, C3, C5, C6, C61, H2 and P4.
- Baud rates up to 921600, MD5 verification of every image after writing, and a target reset afterwards.
- Serial monitor in the browser, which shows the boot log of the freshly flashed firmware.
- WiFi station mode with an access point as fallback, and mDNS (`http://esp-flasher.local/`).
- JSON API for scripting.

## Wiring

| Flasher (esp32dev) | Flasher (esp32s3) | Flasher (xiao_esp32s3) | Target |
|---|---|---|---|
| GPIO16 (RX) | GPIO18 (RX) | D10 / GPIO9 (RX) | TX0 (U0TXD) |
| GPIO17 (TX) | GPIO17 (TX) | D9 / GPIO8 (TX) | RX0 (U0RXD) |
| GPIO25 | GPIO4 | D7 / GPIO44 | EN / CHIP_PU |
| GPIO26 | GPIO5 | D8 / GPIO7 | Boot strapping pin (see below) |
| GND | GND | GND | GND |

The boot strapping pin depends on the target chip:

| Target | Boot pin | Bootloader offset |
|---|---|---|
| ESP32, ESP32-S2, ESP32-S3 | GPIO0 | 0x1000 (ESP32, S2), 0x0 (S3) |
| ESP32-C2, C3, C6, H2, C61 | GPIO9 | 0x0 |
| ESP32-C5 | GPIO28 | 0x2000 |
| ESP32-P4 | GPIO35 | 0x2000 |

For the C5 and P4, confirm the boot pin in the chip's datasheet.

Notes:

- Both boards need a common GND. Power the target from its own supply or from the flasher's 3V3 pin if the target draws little current.
- The EN and boot lines work like open-drain outputs: the flasher pulls them low and otherwise leaves them as inputs with pull-up. Dev boards have their own pull-ups; bare modules need 10 kΩ pull-ups on EN and the boot pin.
- All pins can be changed in the web UI (**Target wiring**), over the serial console, or via build flags in `platformio.ini`. The UI rejects pins the host board needs itself (flash, PSRAM, USB). On the XIAO ESP32-S3 it lists the header pins by name (D0 to D10).
- EN is optional (`-1`). Without it, the flasher holds the boot pin low and asks you to press RESET on the target within 20 seconds; after flashing, press RESET again to start the new firmware. Without a boot pin wire either, hold the target's BOOT button while pressing RESET.
- Only the UART download mode is used. Targets that only expose native USB (USB-Serial/JTAG) need their UART0 pins wired.

## Build and install

```bash
pio run -e esp32dev -t upload      # classic ESP32 dev board, 4 MB flash
pio run -e esp32s3 -t upload       # ESP32-S3 DevKitC-1, 8 MB flash
pio run -e xiao_esp32s3 -t upload  # Seeed Studio XIAO ESP32-S3, 8 MB flash
pio device monitor
```

The UI is compiled into the firmware, so no filesystem upload is needed. LittleFS is formatted on the first start.

After shrinking the `spiffs` partition in a partition table, erase that region once (or the whole flash with `pio run -t erase`). Otherwise LittleFS fails to mount the old, larger filesystem and the board reboots in a loop.

## First start

1. Without stored WiFi credentials, the flasher opens the access point `ESP-Flasher-XXXX` (the last four hex digits of its MAC address) with the password `flasher123`.
2. Connect and open `http://192.168.4.1/`.
3. In the **WiFi** card, click **Scan**, pick your network, enter the password and click **Save WiFi**. The settings apply at once, without a restart. The flasher then answers at `http://esp-flasher.local/`; the settings panel and the serial log show its IP address.

WiFi behaviour with a stored network:

- At boot the flasher joins the network. If the network is not found or rejects the password, it opens its access point at once (after at most 15 seconds without an answer).
- It keeps retrying the network in the background. Once connected, it closes the access point as soon as no client has used it for 15 seconds (after 10 minutes at the latest).
- If an established connection drops for 10 seconds, the access point opens again.

### Serial console

Over USB at 115200 baud: `wifi "My SSID" password`, `wifi clear` (access point only), `pins <rx> <tx> <en> <boot>`, `status`, `restart`, `help`.

Change the access point password in the **WiFi** card, or with `-DDEFAULT_AP_PASSWORD=\"...\"`.

## Flashing a target

1. Drop the `.bin` files onto the upload area. The UI suggests an offset from the file name (`bootloader`, `partitions`, `boot_app0`, `merged`, everything else 0x10000). Check the offsets, then either:
   - click **Flash now (not stored)**: the files stream straight from the browser into the target. Nothing is stored on the flasher, so any image size works. Steps 2 to 4 are not needed.
   - click **Store on flasher** to keep them for flashing more boards later.
2. Tick the images to flash. A new upload replaces the selection of an image at the same offset.
3. Click **Detect chip** to check the wiring (optional).
4. Choose the baud rate and the target's flash size, then click **Flash selected images**.

The flasher resets the target into the bootloader, writes each image, verifies its MD5 and resets the target into the new firmware. With the serial monitor enabled, the boot log appears right after the reset.

### Where to find the images

PlatformIO (`.pio/build/<env>/`):

| File | Offset |
|---|---|
| `bootloader.bin` | 0x1000 on ESP32/S2, 0x0 on S3/C3/C6/H2, 0x2000 on C5/P4 |
| `partitions.bin` | 0x8000 |
| `boot_app0.bin` (from `~/.platformio/packages/framework-arduinoespressif32/tools/partitions/`) | 0xe000 |
| `firmware.bin` | 0x10000 |

ESP-IDF lists the offsets in `build/flasher_args.json`. A merged image (`esptool merge-bin`) goes to 0x0 as a single file. To update only the application of a device that already has a bootloader and a partition table, flash `firmware.bin` at 0x10000.

## HTTP API

All POST endpoints take form-encoded parameters and return `{"ok": true}` or `{"ok": false, "error": "..."}`.

| Method | Path | Parameters |
|---|---|---|
| GET | `/api/status` | `log` (first log line), `mon` (monitor position): state, progress, chip, new log lines and serial output |
| GET | `/api/files` | Stored images and storage usage |
| POST | `/api/upload?offset=0x10000` | multipart file field `file`; add `&flash=1` (and optionally `baud`, `flashSize`, `verify`, `reset`) to flash the image right after the upload |
| POST | `/api/delete` | `file` (stored name, e.g. `00010000_firmware.bin`) |
| POST | `/api/flash` | `files` (comma-separated stored names), `baud`, `flashSize` (bytes), `verify` (0/1), `reset` (0/1) |
| POST | `/api/flash-direct` | multipart, one `file` part per image; `offsets` and `sizes` (comma-separated, one entry per part, in order), optional `names`, plus the `/api/flash` options. Nothing is stored; the response arrives when the job has finished and carries its result |
| POST | `/api/detect`, `/api/reset`, `/api/cancel` | none |
| POST | `/api/monitor` | `enabled` (0/1), `baud`, `clear` (0/1) |
| GET/POST | `/api/config` | `ssid`, `pass`, `appass`, `rx`, `tx`, `en`, `boot` |
| GET | `/api/scan` | Starts a WiFi scan; call again until `running` is false to get `networks` |
| POST | `/api/reboot` | none |

Example: flash bootloader, partition table and application directly, without storing them. The call returns when flashing has finished.

```bash
F=http://esp-flasher.local
B=.pio/build/esp32dev
size() { stat -c %s "$1" 2>/dev/null || stat -f %z "$1"; }
curl -F file=@$B/bootloader.bin -F file=@$B/partitions.bin -F file=@$B/firmware.bin \
  "$F/api/flash-direct?offsets=0x1000,0x8000,0x10000&sizes=$(size $B/bootloader.bin),$(size $B/partitions.bin),$(size $B/firmware.bin)&baud=921600"
```

Store an application and flash it in one request, then follow the job:

```bash
curl -F file=@.pio/build/esp32dev/firmware.bin "$F/api/upload?offset=0x10000&flash=1&baud=921600"
curl -s "$F/api/status" | jq '{state, phase, done, total, error}'
```

Several stored images in one job:

```bash
curl -d files=00001000_bootloader.bin,00008000_partitions.bin,0000e000_boot_app0.bin,00010000_firmware.bin \
     -d baud=460800 -d flashSize=4194304 "$F/api/flash"
```

Images are stored as `/fw/<offset in hex, 8 digits>_<name>`, so the offset is part of the stored name.

## How it works

- `src/EspLoader.*` implements the ROM bootloader protocol: SLIP framing, reset sequence over EN and the boot pin, `SYNC`, chip detection (`GET_SECURITY_INFO`, falling back to the magic register), `CHANGE_BAUDRATE` (including esptool's crystal correction for the ESP32), `SPI_ATTACH`, `SPI_SET_PARAMS`, `FLASH_BEGIN`/`FLASH_DATA` in 1 KB blocks, and `SPI_FLASH_MD5`.
- `src/Flasher.*` runs jobs in their own FreeRTOS task. The task is the only user of the target UART, and it also feeds the serial monitor.
- `src/main.cpp` holds the WiFi setup, the settings in NVS and the HTTP API.
- `src/web_ui.h` contains the single-page UI.

The flasher talks to the ROM loader directly and does not upload esptool's RAM stub, so writes are uncompressed. Measured with a XIAO ESP32-S3 flashing an ESP32-D0WD-V3 (300 to 340 KB of images; times include erase, write and MD5 verification, except at 115200 where verification was off; the last column is extrapolated):

| Baud rate | Throughput | 1 MB takes about |
|---|---|---|
| 115200 | 9.6 KB/s | 105 s |
| 460800 | 28.8 KB/s | 35 s |
| 921600 | 43.4 KB/s | 24 s |

## Limitations

- No compressed transfer, no full chip erase (both need the stub loader). `FLASH_BEGIN` erases only the regions it writes.
- A cancelled or failed job leaves the region it was writing erased: the target does not boot until that image is flashed again.
- While a direct flash runs, the flasher's web server serves only that request; the UI shows the progress of the upload, which runs at flash speed.
- The flash size is not detected; select it in the UI. It only limits which offsets are accepted.
- No flash encryption or secure-boot workflows.
- The web UI has no authentication. Use it on a trusted network, or set an access point password.
- ESP32-C2 targets with a 26 MHz crystal and ESP32-C5 targets with a mismatched crystal need 115200 baud, because esptool's crystal corrections for those chips are not implemented.

## Tests

Tested on hardware with a Seeed Studio XIAO ESP32-S3 as flasher and an ESP32-D0WD-V3 dev board as target: chip detection, a full flash (bootloader, partition table, boot_app0, application) with MD5 verification and reset, an application-only update, 115200/460800/921600 baud, cancelling a running job, the serial monitor, WiFi with access point fallback, and the API's error paths.

`test/qemu/run.sh` builds `EspLoader.cpp` for the host and runs it against a chip emulated by [Espressif's QEMU fork](https://github.com/espressif/qemu/releases) in download mode. The test checks connect, chip detection, writes at three offsets, MD5 verification and the resulting flash image byte for byte.

```bash
QEMU_DIR=~/tools/qemu test/qemu/run.sh esp32c3
```

Verified with QEMU `esp-develop-9.2.2-20261109` on ESP32, ESP32-S3, C3, C5, C6 and H2. Known emulator issues: the emulated ESP32 ROM stops answering after a baud change (esptool behaves the same, so the script keeps 115200 for it), and the emulated ESP32-S3 ROM sometimes panics on the first `SYNC`.

## License

MIT, see [LICENSE](LICENSE).
