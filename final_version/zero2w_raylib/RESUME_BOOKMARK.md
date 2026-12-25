# Resume Bookmark — Pi Zero 2 W 3D Storage Deployment

**Status:** Waiting on a **microSD card** (16 GB–32 GB, Class 10 / A1) for the Raspberry Pi Zero 2 W.
**Git Branch:** `fork/3d-render-touchscreen-leds`
**Antigravity Conversation ID:** `8b06edb4-cfe5-4be8-9583-f16a8d4e59bf`

---

## What Is Already Built & Verified
- **3D Touchscreen App (`zero2w_raylib/`):**
  - Full blue-and-black color scale across UI, 3D cabinet, and 45 WS2812B LEDs.
  - Zoom controls (`-`, `100%`, `+`, scroll wheel, keyboard `+`/`-`/`0`).
  - Left-side **Bucket Index** (location, LED `#0..44`, component type, item name, parsed value, stock count, live flash pattern, Column-1 sub-slots, flash legend).
  - **Search menu (`Find` tab)** with physical keyboard typing + built-in capacitive **Touch Keys** (QWERTY + 0–9).
  - **45 per-subsection & per-bin WS2812B LEDs** on **GPIO 10 / SPI0 MOSI** using uniform blue flashing patterns (`Solid` OK, `Slow Blink` Low, `2x Flash` Critical, `Rapid Flash` Out of stock).
  - Adjustable **Global & per-item Low/Critical flash thresholds** saved to `led_config.cfg`.
  - **1-minute inactivity sleep mode** (10 FPS dim sleep screen, safe wake tap, steady LEDs off while low-stock flashes stay active, `Sleep Now` button, `--sleep-sec`).
  - **Auto-boot kiosk installer** (`kiosk/install_kiosk.sh`) for both `--desktop` and `--drm`.
  - **Portable Pi builder (`install_on_pi.sh` + `make pi-package`)** that builds static `libraylib.a` on the Pi and produces a single self-contained `./dist/` folder with one standalone executable.

---

## Next Steps When Your MicroSD Card Arrives

1. **Flash Raspberry Pi OS** onto the microSD card with Raspberry Pi Imager (`sudo dnf install rpi-imager`):
   - Device: **Raspberry Pi Zero 2 W**
   - OS: **Raspberry Pi OS (64-bit)** (Desktop for `--desktop`, or Lite for fastest `--drm` kiosk boot)
   - In **Edit Settings**, pre-set **username/password**, **Wi-Fi**, and **Enable SSH**.
2. **Insert the microSD card and power on the Pi Zero 2 W** (plugging a micro-USB data cable into the inner `USB` port from your PC is enough power for setup; wait ~1–2 minutes for first boot).
3. **Pack & transfer the bundle from this Fedora PC:**
   ```bash
   cd /home/j_s/projects/Database_Project/final_version/zero2w_raylib
   make pi-package
   scp -r storage_3d_pi_bundle <pi_user>@<pi_host>.local:~/
   ```
4. **Build the standalone static executable & enable auto-boot on the Pi:**
   ```bash
   ssh <pi_user>@<pi_host>.local "cd ~/storage_3d_pi_bundle && ./install_on_pi.sh --desktop && sudo reboot"
   ```
   *(Use `--drm` instead of `--desktop` if you flashed Raspberry Pi OS Lite.)*
5. **Hardware hookup (once on a 5V 3A power supply):**
   - **Capacitive Touchscreen:** 4.3" or 5" 800×480 mini-HDMI + USB capacitive touch display (uses 0 GPIO pins).
   - **45 WS2812B LEDs:** Pin 19 (`GPIO 10 / SPI0 MOSI`) → 330–470 Ω resistor → `DIN`, plus common `GND` and `5V`.
   - Use **`LED Chase`** in the `Edit` tab to confirm LED `#0..44` wiring order (`Serp` vs `Raster`).
