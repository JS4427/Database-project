#ifndef RENDER3D_H
#define RENDER3D_H

#include "storage_static.h"
#include <stdint.h>

/* Standard 2.8"/3.2" SPI TFT resolution (320x240 RGB565 = 153,600 bytes) */
#define DISP_W 320
#define DISP_H 240
#define VIEW3D_W 196
#define SIDEBAR_X VIEW3D_W
#define SIDEBAR_W (DISP_W - VIEW3D_W)

typedef struct {
	float yaw;
	float pitch;
	float dist;
	int sel_col;      /* 1..3 */
	int sel_row;      /* 1..3 */
	int sel_layer;    /* 1..3 */
	int sel_sub;      /* 1..3 */
	int layer_filter; /* 0=All, 1..3=single layer */
	int dirty_save;   /* set to 1 when quantity changes */
} PicoUIState;

void pico_ui_init(PicoUIState *ui);

/* Render full 320x240 RGB565 frame into fb[DISP_W * DISP_H] */
void pico_render_frame(uint16_t *fb, const PicoStorage *st, const PicoUIState *ui);

/* Handle a touch tap at (tx, ty) in screen pixels (0..DISP_W-1, 0..DISP_H-1) */
void pico_handle_tap(PicoStorage *st, PicoUIState *ui, int tx, int ty);

/* Helper: convert 8-bit RGB to RGB565 */
static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

#endif /* RENDER3D_H */
