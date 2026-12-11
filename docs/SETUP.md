# Firmware setup and updates

Firmware: ESPHome, `firmware/leaf-logger.yaml`. GitHub Actions compiles it on every push.
Pushes to `main` also publish the install page and the firmware to GitHub Pages:
<https://guillaumeds.github.io/S3ATOM_NissanLeaf/>. The CoreS3 SE downloads its updates from there over Wi-Fi.
No tokens or secrets are needed.

## 1. One-time GitHub settings

- Repo **Settings → General → Default branch → `main`**.
- Repo **Settings → Pages → Build and deployment → Source: Deploy from a branch → `gh-pages` / `(root)` → Save**
  (the `gh-pages` branch appears after the first build on `main`).
- Optional: **Settings → Secrets and variables → Actions → New repository secret** `AP_PASSWORD`
  = password for the fallback hotspot `Leaf-Logger-Setup`. Without it the password is `leaf-setup`.
  This repository is public, so the default password is visible to anyone.

Then re-run the latest workflow on `main` (Actions → *Build & deploy* → *Run workflow*) so the page goes live.

## 2. First install from an Android phone (once)

No root, no app to install: Chrome on Android reaches USB devices through WebUSB, and the install page
uses ESP Web Tools 10.5, which drives the ESP32-S3's own USB port that way.

Needs:
- Chrome on Android, up to date. Not Firefox, and not an iPhone.
- A USB-C to USB-C **data** cable (a charge-only cable shows nothing). If the phone has micro-USB, a USB OTG adapter.
- The phone has to support USB host (OTG). Almost every phone from the last few years does.

Steps:
1. Put the CoreS3 SE in **download mode**: plug it into the phone, then hold the **RST** button on the
   underside for about 3 seconds until the green light inside comes on, and let go (the light goes out).
   The phone powers the CoreS3 through the cable.
2. In Chrome open <https://guillaumeds.github.io/S3ATOM_NissanLeaf/> and press *Connect & install*.
3. Pick the device in the list (usually "USB JTAG/serial debug unit") and allow Chrome to use it.
   If Android pops up its own "Open with…" dialog, dismiss it.
4. Choose *Install Leaf Logger* and allow the erase. About a minute.
5. When it finishes, short-press **RST** once so the new firmware starts.
6. Wi-Fi: if *Connect to Wi-Fi* is offered, enter the home Wi-Fi there. If not (normal on a phone, because the
   USB connection drops when the CoreS3 restarts): in the phone's Wi-Fi settings join `Leaf-Logger-Setup`
   (password `leaf-setup`), and pick the home network on the page that opens. If the page doesn't open by
   itself, browse to `http://192.168.4.1/`.
7. Unplug. Power it from anything; from now on updates arrive over Wi-Fi.

The screen stays dark with this first firmware. That is expected; the screen code comes in a later update.

**If the page doesn't find the device:** check the cable carries data (try one that works for file transfer
with a laptop), redo step 1, and close other apps that might hold the USB device.

**Fallback on the phone, ESP32Tool:** open <https://jason2866.github.io/esp32tool/> in Chrome (it also
uses WebUSB, and its author lists the ESP32-S3's own USB as tested on Android). Download
`leaf-logger.factory.bin` from the install page first, then in ESP32Tool connect, and write that file at
address **0x0**. Wi-Fi is then set from the `Leaf-Logger-Setup` hotspot (step 6).

**Fallback, laptop:** the same install page works in Chrome or Edge on any laptop whose USB works.

## 3. Updates (no cable)

Edit, commit, push to `main`. About 3–5 minutes later the build is published; the CoreS3 checks 60 s after
boot and every 5 minutes (or *Check for firmware update now* on its page), then installs and restarts by
itself. GitHub Pages may cache the manifest for up to 10 minutes.

If an update fails to start properly, the bootloader goes back to the previous firmware by itself
("OTA rollback"). Leave the CoreS3 powered for 2 minutes after an update so the new firmware can confirm itself.

## 4. Status page

On the home Wi-Fi: <http://leaf-logger.local/> (Android often can't resolve `.local` names: use the IP address
from the router's device list). It shows the firmware version, Wi-Fi network and signal, uptime, and buttons
for *Check for firmware update now* and *Restart*.

Since Stage 2 (firmware 2026.12.11.10) it also shows:

- **GPS**: status, latitude/longitude, altitude, speed, course, satellites, HDOP, UTC time, sentence count.
  At boot the firmware listens on G18 then G17 (M5-Bus pins 15/16), 115200 then 9600 baud, 3 s each, and drives
  the other pin as TX only after valid NMEA arrives. *GPS status* names the pin it found; "looking for the GPS"
  that never ends means no data on either pin (wiring or GPS power).
- **CAN** (Car-CAN, 500 kbit/s, listen-only: never transmits or acknowledges): status, frames/s, total frames,
  distinct IDs seen, and *Motor speed (0x176)* / *Motor power (0x260)*, both decoded from the AZE0 database and
  unverified on the 2010 ZE0 until checked against a drive. "No frames yet" is expected while the OBD cable is
  not plugged into a car that is on.

## 5. Flash layout (fixed by the first install)

The partition table is written only by the USB install; Wi-Fi updates can't change it. It is sized for the
full logger, so the USB install never has to be repeated:

| Partition | Size | Use |
|---|---|---|
| app0 / app1 | 3.75 MB each | Firmware: one runs, the other receives the next update |
| nvs | 448 KB | Wi-Fi credentials and settings |
| logbuf | 7.94 MB | Flash buffer for logs when there is no Wi-Fi or SD card |
| coredump | 64 KB | Last crash, for remote diagnosis |

The CI log prints the generated table (step *Show partition table*).
