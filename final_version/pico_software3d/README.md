# Path B: Raspberry Pi Pico / Pico 2 + Software 3D Renderer (SPI Touchscreen)

This fork implements a zero-dependency, pixel-based **3D software renderer** in C designed for the **Raspberry Pi Pico (RP2040)** or **Pico 2 (RP2350)** driving a small 320×240 SPI TFT touchscreen.

## Recommended Touchscreen Hardware
- **2.8" or 3.2" 320×240 SPI TFT with ILI9341 or ST7789 + touch**
  - Example plug-and-play module: **Waveshare Pico-ResTouch-LCD-2.8** (or standard ILI9341 + XPT2046 SPI breakout).
  - Runs directly off the Pico's SPI pins (`spi0`/`spi1`) with DMA flush.

## Memory Budget (RP2040-Safe)
- Framebuffer (`320 × 240 × 2 bytes` RGB565): **153.6 KB**
- Fixed-size storage pool (`storage_static.c`, zero `malloc`): **~5.5 KB**
- Total static RAM: **~160 KB** (fits comfortably inside RP2040's 264 KB SRAM and RP2350's 520 KB SRAM).

## Features
- Flat-shaded 3D boxes with directional face shading, back-face culling, and Painter's algorithm back-to-front sorting.
- Column 1 bins split into 3 distinct sub-sections; empty slots render as subtle wireframes so interior bins stay visible.
- Built-in 5×7 bitmap font and touch sidebar: rotate `<`/`>`, layer isolation (`ALL`/`L1`/`L2`/`L3`), sub-section tabs (`S1`/`S2`/`S3`), stock adjust (`-10`/`-1`/`+1`/`+10`), and `PREV`/`NEXT` item cycling.
- Compatible with the same 9-field CSV format as `../database.db`.

## Testing Locally on Your PC (Host Simulator)
You can compile and run the exact Pico 3D renderer right now with plain `gcc`:
```bash
make run
```
This outputs `preview_iso.ppm` and `preview_layer1.ppm` showing the exact 320×240 RGB565 pixels the Pico will send to the SPI screen.

## Building for Raspberry Pi Pico (Pico SDK)
1. Install the [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk) and set `PICO_SDK_PATH`.
2. Fill in the 3 hardware hooks in `pico_main.c` (`display_init`, `display_flush_rgb565`, `touch_read`) for your specific TFT/touch wiring.
3. Build the `.uf2` firmware:
```bash
mkdir build && cd build
cmake ..
make -j4
```
Flash `pico_storage_3d.uf2` onto the Pico in BOOTSEL mode.
