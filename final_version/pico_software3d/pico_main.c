/*
 * Raspberry Pi Pico / Pico 2 Entrypoint for the Software 3D Storage Renderer
 *
 * Target hardware:
 *   - Raspberry Pi Pico (RP2040) or Pico 2 (RP2350)
 *   - 320x240 SPI TFT display (ILI9341 or ST7789)
 *   - SPI/I2C touch controller (XPT2046 resistive or FT6236 capacitive)
 *
 * Wire your display & touch driver into display_init(), display_flush_rgb565(),
 * and touch_read() below. Everything else (3D projection, flat-shaded boxes,
 * touch UI, and fixed-memory storage grid) is already self-contained in
 * render3d.c and storage_static.c.
 */

#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "render3d.h"
#include "storage_static.h"

/* 320x240 RGB565 framebuffer (153.6 KB — fits in RP2040's 264 KB / RP2350's 520 KB SRAM) */
static uint16_t framebuffer[DISP_W * DISP_H];
static PicoStorage storage;
static PicoUIState ui;

/* ---- Hardware Abstraction Hooks (adapt pins to your TFT breakout) ---- */

static void display_init(void)
{
	/* Example: initialize spi0 at 40-62.5 MHz and send ILI9341/ST7789 init sequence */
}

static void display_flush_rgb565(const uint16_t *fb)
{
	/*
	 * Set display address window (0..DISP_W-1, 0..DISP_H-1) and DMA-transfer
	 * DISP_W * DISP_H * 2 bytes over SPI (byte-swapped to big-endian if required
	 * by ILI9341/ST7789).
	 */
	(void)fb;
}

static int touch_read(int *out_x, int *out_y)
{
	/*
	 * Poll XPT2046 (SPI) or FT6236 (I2C) and map raw ADC coords to
	 * 0..DISP_W-1, 0..DISP_H-1. Return 1 while touched, 0 otherwise.
	 */
	(void)out_x;
	(void)out_y;
	return 0;
}

static void storage_save_to_flash_or_sd(const PicoStorage *st)
{
	/* Serialize CSV via pico_storage_format_csv() to LittleFS in flash or an SD card */
	static char csv_buf[4096];
	(void)pico_storage_format_csv(st, csv_buf, sizeof(csv_buf));
}

int main(void)
{
	stdio_init_all();
	display_init();

	pico_storage_init(&storage);
	pico_storage_load_demo(&storage);
	pico_ui_init(&ui);

	pico_render_frame(framebuffer, &storage, &ui);
	display_flush_rgb565(framebuffer);

	int was_touched = 0;
	while (1) {
		int tx = 0, ty = 0;
		int touched = touch_read(&tx, &ty);

		/* Trigger on rising edge (finger down) */
		if (touched && !was_touched) {
			pico_handle_tap(&storage, &ui, tx, ty);
			if (ui.dirty_save) {
				storage_save_to_flash_or_sd(&storage);
				ui.dirty_save = 0;
			}
			pico_render_frame(framebuffer, &storage, &ui);
			display_flush_rgb565(framebuffer);
		}
		was_touched = touched;
		sleep_ms(16);
	}
	return 0;
}
