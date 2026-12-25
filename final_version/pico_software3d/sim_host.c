/*
 * Host Preview Simulator for the Raspberry Pi Pico Software 3D Renderer
 *
 * Compiles with plain gcc (zero external dependencies) and executes the exact
 * same 320x240 RGB565 software 3D renderer that runs on the RP2040/RP2350,
 * saving preview frames as PPM images.
 */

#include "render3d.h"
#include "storage_static.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t fb[DISP_W * DISP_H];

static int write_ppm(const char *path, const uint16_t *pixels)
{
	FILE *f = fopen(path, "wb");
	if (!f) {
		perror("fopen");
		return 0;
	}
	fprintf(f, "P6\n%d %d\n255\n", DISP_W, DISP_H);
	for (int i = 0; i < DISP_W * DISP_H; i++) {
		uint16_t c = pixels[i];
		uint8_t rgb[3];
		rgb[0] = (uint8_t)(((c >> 11) & 0x1Fu) * 255u / 31u);
		rgb[1] = (uint8_t)(((c >> 5)  & 0x3Fu) * 255u / 63u);
		rgb[2] = (uint8_t)(( c        & 0x1Fu) * 255u / 31u);
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
	return 1;
}

static void load_db_file(PicoStorage *st, const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		printf("Could not open '%s', falling back to built-in demo data.\n", path);
		pico_storage_load_demo(st);
		return;
	}
	char buf[8192];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	pico_storage_parse_csv(st, buf);
}

int main(int argc, char **argv)
{
	const char *db_path = (argc > 1) ? argv[1] : "../database.db";
	const char *out_path = (argc > 2) ? argv[2] : "preview_iso.ppm";

	PicoStorage st;
	PicoUIState ui;
	pico_storage_init(&st);
	load_db_file(&st, db_path);
	pico_ui_init(&ui);

	/* Render default isometric view (highlighting Bin 1,1,L1 Sub 1 = 10K Resistor) */
	pico_render_frame(fb, &st, &ui);
	if (write_ppm(out_path, fb)) {
		printf("Wrote %s (%dx%d RGB565 software 3D render, %d items loaded)\n",
		       out_path, DISP_W, DISP_H, st.item_count);
	}

	/* Also simulate tapping NEXT and rotating to demonstrate interactive state */
	if (argc <= 2) {
		/* Tap "L1" layer filter button + "NEXT" item + rotate right */
		pico_handle_tap(&st, &ui, 74 + 1 * 30 + 5, DISP_H - 15); /* L1 */
		pico_handle_tap(&st, &ui, SIDEBAR_X + 6 + 65, 24 + 28 + 78 + 12 + 36 + 8); /* NEXT */
		pico_handle_tap(&st, &ui, 45, DISP_H - 15); /* rotate > */
		pico_render_frame(fb, &st, &ui);
		if (write_ppm("preview_layer1.ppm", fb)) {
			printf("Wrote preview_layer1.ppm (simulated L1 filter + NEXT + rotate)\n");
		}
	}

	return 0;
}
