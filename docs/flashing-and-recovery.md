# Flashing, Backup & Recovery Guide — Avocado OS on Metalio E-Ink 4 Plus (`esp32s31`)

## 1. Golden Rule: Always Save a Verified 16 MiB Full Backup First

Before flashing **any** firmware onto your Metalio E-Ink 4 Plus:
1. Charge the device above **50%** and use a reliable **USB-C data cable** (charge-only cables will not appear).
2. If Virtual USB Disk mode is active on the reader, turn it off first.
3. Put the device in ESP32-S31 ROM Download Mode: **hold AI (Boot, orange side key) + Power together for ~3 seconds, then release** (the screen freezes — that is normal).
4. Make a **verified 16,777,216-byte (16 MiB)** full flash backup using either the Chrome Web Flasher (recommended) or the CLI script.
5. Copy both the `.bin` backup and `.sha256` file to a second safe drive.

> Your microSD card (books, audiobooks, fonts, dictionary, wallpapers) is **never touched** during backup, flashing, or recovery.

---

## 2. Recommended: Local Chrome Web Flasher (`web-flasher/`)

Works **100% offline** in Google Chrome, Chromium, or Microsoft Edge on desktop.

### Launch locally (recommended — auto-detects newly built firmware):
```bash
cd /home/fiamanillah/Projects/metalio-minimal-fw
./web-flasher/serve.sh
```
Open `http://127.0.0.1:8765/` in Chrome/Edge (or open `web-flasher/index.html` directly from disk via `file://`).

> **Linux tip:** If Chrome reports "Access Denied" on `/dev/ttyACM0`, run once and log out/in:
> ```bash
> sudo usermod -aG uucp,dialout "$USER"
> ```

### Step-by-step inside the Web Flasher:
1. **Step 1 — Connect & Verify:** Click **Connect Metalio via USB** and select `USB JTAG/serial debug unit`. The tool strictly verifies the chip is `ESP32-S31` before enabling any read/write.
2. **Step 2 — 16 MiB Full Backup:** Click **Start Full 16 MiB Backup**. It reads all 16 MiB in 512 KiB chunks, verifies bit-for-bit against the ESP32-S31's hardware MD5 (`flashMd5sum`), and downloads `metalio-eink4plus-backup-YYYYMMDD-HHMMSS.bin` + `.sha256`.
3. **Step 3 — Install or Update Avocado OS:**
   - **First-time install:** Drop `avocado-full-v*.bin` (or click **Load Built Firmware**), choose **Full OS Install**, confirm, and flash.
   - **Future Avocado OS updates:** Drop the new `avocado-app-v*.bin` (and `ota_data_initial.bin`), choose **Update Firmware — Keep Settings** (`0x80000`), and flash — your Wi-Fi, VCOM calibration, and settings stay intact!
4. **Step 4 — Emergency Restore:** At any time, select your verified 16 MiB backup `.bin` and restore cleanly back to stock DuoReader.
5. **Step 5 — Post-Flash Serial Boot Monitor:** Disconnect the flasher and open the built-in 115200 baud Serial Monitor to inspect live Avocado OS boot logs.

---

## 3. Building Avocado OS Firmware (ESP-IDF v6.1)

One-time ESP-IDF v6.1 setup for `esp32s31`:
```bash
mkdir -p ~/esp && cd ~/esp
git clone -b release/v6.1 --recursive https://github.com/espressif/esp-idf.git esp-idf-v6.1
cd esp-idf-v6.1 && ./install.sh esp32s31
```

Build Avocado OS for `470-global` (Metalio E-Ink 4 Plus):
```bash
cd /home/fiamanillah/Projects/metalio-minimal-fw
./firmware/tools/build_firmware.sh
```
This packages flash-ready outputs in `build-fw/out/`:
- `avocado-full-v<VERSION>.bin` — Complete merged image (`0x0`, first-time install)
- `avocado-app-v<VERSION>.bin` — Application image (`0x80000`, Keep-Settings USB update & Wi-Fi Web OTA)
- `ota_data_initial.bin` — Boot selector (`0xd000`)
- `SHA256SUMS.txt` & `manifest.json` (auto-loaded by `./web-flasher/serve.sh`)

---

## 4. Command-Line Backup, Flash & Restore (Alternative)

```bash
# 1. Save verified 16 MiB backup + .sha256
./firmware/tools/backup_and_flash.sh backup /dev/ttyACM0

# 2. Flash Avocado OS (refuses unless backup is exact 16 MiB + SHA-256 verified)
./firmware/tools/backup_and_flash.sh flash build-fw/out/avocado-full-v0.7.0.bin metalio-backup-XXXX.bin /dev/ttyACM0

# 3. Restore back to stock DuoReader at any time
./firmware/tools/backup_and_flash.sh restore metalio-backup-XXXX.bin /dev/ttyACM0
```
