# Path A: Raspberry Pi Zero 2 W + Capacitive Touchscreen + 45 Per-Slot LEDs

This fork runs a GPU-accelerated 3D `raylib` touchscreen UI on a **Raspberry Pi Zero 2 W**, drives **45 individual addressable RGB LEDs (WS2812B / NeoPixel)**—one for every compartment and Column-1 sub-section—using just **1 GPIO pin**, and auto-boots straight into fullscreen kiosk mode on power-up.

---

## Hardware Shopping & Wiring Guide

### 1. Capacitive Touchscreen (0 GPIO Pins Used!)
> **Important Pi Zero 2 W note:** The Pi Zero 2 W does **not** have a DSI display port (only full-size Pi 3/4/5 do). Use a **mini-HDMI + USB capacitive touchscreen** so all 40 GPIO pins stay completely free.

- **Recommended:** **4.3" or 5" 800×480 HDMI Capacitive Touch LCD** (e.g., Waveshare 4.3" / 5" HDMI LCD Capacitive).
  - **Video:** Pi Zero 2 W mini-HDMI → HDMI on display (60 FPS GPU accelerated).
  - **Touch:** Pi Zero 2 W micro-USB data port (via OTG adapter) → USB Touch port on display (standard Linux HID touch, zero driver setup).
  - **GPIO pins used:** **0**.

### 2. 45 Per-Slot LEDs (1 GPIO Pin for All 45 Compartments!)
Every row has **5 LEDs** (`Col 1 Sub 1`, `Col 1 Sub 2`, `Col 1 Sub 3`, `Col 2`, `Col 3`) × 3 rows × 3 layers = **45 WS2812B LEDs** (`LED #0..44`) on a single daisy-chained strip:

```
Row layout (5 LEDs per row, 15 per layer, 45 total):
  [ Col1-S1 | Col1-S2 | Col1-S3 ]   [   Col2   ]   [   Col3   ]
     LED 0     LED 1     LED 2         LED 3          LED 4
```

- **Serpentine (default):** Rows zig-zag left→right then right→left, and Layer 2 reverses row order back→front so you never need long jumper wires between rows or layers.
- **Raster (toggleable in UI):** Always left→right (`S1, S2, S3, C2, C3`), `r1→r3`, `L1→L3`.
- Use **LED Test Chase** in the `Low` tab to step through `LED #0 → #44` one compartment at a time and verify your physical strip matches the 3D view.

| Pi Zero 2 W Pin | Signal | Connects To |
|---|---|---|
| **Pin 19 (GPIO 10 / SPI0 MOSI)** | Data (`DIN`) | Through a **330–470 Ω resistor** to WS2812B `DIN` *(add a 3.3V→5V 74AHCT125 level shifter for long data runs)* |
| **Pin 6 / Pin 9 / Pin 14 (GND)** | Ground | Common `GND` with WS2812B strip & 5V power supply |
| **5V Power Supply** | `5V` | WS2812B `5V` rail *(at default 25% brightness, 45 LEDs draw ~150–450 mA max; use a 5V 3A supply + 470–1000 µF capacitor across 5V/GND)* |

**Remaining free GPIOs:** **25 GPIO pins** stay free for buzzers, physical buttons, RFID/barcode readers, or sensors.

### 3. Blue & Black Scale + LED Flash Patterns (Stock Count Indicator)
The entire UI, 3D cabinet, and all 45 LEDs use a cohesive blue-and-black color scale—stock count is indicated by distinct flashing patterns:
- **Solid ON:** Stock OK (`quantity > low_threshold`) *(toggleable via `OK: Solid / Off`)*
- **Slow Blink (0.6 s on / 0.6 s off):** Low stock (`crit_threshold < quantity <= low_threshold`)
- **Double Flash (2x quick pulses + pause):** Critical stock (`0 < quantity <= crit_threshold`)
- **Rapid Flash (5 Hz strobe):** Out of stock (`quantity == 0`)
- **Off:** Empty / unassigned slot

### 4. On-Screen Controls
- **Left Bucket Index:** Shows the selected bucket's location, LED index (`#0..44`), component type, item name, parsed value (e.g., `10K Ohms`, `100uH`, or `N/A`), stock count, active Low/Critical thresholds, live blue flash pattern indicator, Column-1 sub-slots, and flash key.
- **Center 3D View:** Drag to orbit, tap any bin/sub-section to select, tap **`-` / `100%` / `+`** (or scroll / press `+`/`-`/`0`) to zoom smaller or bigger, and filter layers (`All`, `L1`, `L2`, `L3`).
- **Right Controls Panel:**
  - **`Edit`:** Adjust stock (`-10`, `-1`, `+1`, `+10`), tune per-item **Slow Blink (`Low`)** and **2x Flash (`Crit`)** thresholds (`-5`/`-1`/`+1`/`+5`), reset to global rules, move slots, and test the 45-LED strip.
  - **`Find`:** Search components by name, type, or value—type on a keyboard or tap **`Touch Keys`** for the built-in capacitive on-screen keyboard, then tap any match to locate it in 3D.
  - **`Low(N)`:** Adjust **Global Low** and **Global Critical** flash thresholds (`-5`/`-1`/`+1`/`+5`) and view/locate all currently flashing low-stock slots.
  - **`All`:** Browse every item in the storage system.

---

## Building & Auto-Boot Kiosk Setup on Pi Zero 2 W

### Option 1: Raspberry Pi OS with Desktop (Easiest Setup)
```bash
sudo apt update
sudo apt install -y build-essential pkg-config libraylib-dev
cd zero2w_raylib
make
chmod +x kiosk/install_kiosk.sh
./kiosk/install_kiosk.sh --desktop
sudo reboot
```
This enables SPI0 (`/dev/spidev0.0`), disables screen blanking, enables Desktop auto-login, and installs `~/.config/autostart/storage-3d.desktop` launching `./storage_3d_raylib --kiosk`.

### Option 2: Raspberry Pi OS Lite Headless KMS/DRM Kiosk (Fastest Boot, ~12–15s)
Build `raylib` from source with `PLATFORM=PLATFORM_DRM`, then:
```bash
cd zero2w_raylib
make pi-drm
chmod +x kiosk/install_kiosk.sh
./kiosk/install_kiosk.sh --drm
sudo reboot
```
This installs and enables `/etc/systemd/system/storage-3d.service` so the Pi Zero 2 W boots straight into the 3D touchscreen without starting a desktop environment (and automatically restarts on crash).

### CLI Flags
```bash
./storage_3d_raylib [--fullscreen|-f] [--kiosk] [--sleep-sec 60] [--db ../database.db] [--led-cfg led_config.cfg]
```
- `--fullscreen` / `-f`: Fullscreen at native touchscreen resolution.
- `--kiosk`: Fullscreen + hides mouse cursor + ignores accidental `ESC` (exits cleanly on `SIGTERM`, turning off all 45 LEDs).
- `--sleep-sec <N>`: Seconds of inactivity before entering low-power sleep mode (default `60`; set `0` to disable). While asleep, the screen dims to black at 10 FPS and steady LEDs turn off while low-stock alert flashes remain active; any tap or keypress wakes the UI without triggering accidental clicks.
