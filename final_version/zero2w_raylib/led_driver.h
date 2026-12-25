#ifndef LED_DRIVER_H
#define LED_DRIVER_H

#include "storage_core.h"
#include <stdbool.h>
#include <stdint.h>

/*
 * Per-slot physical LED layout across the 3x3x3 cabinet:
 *   Each row has 5 compartments:
 *     Col 1 -> Sub 1, Sub 2, Sub 3  (3 LEDs)
 *     Col 2 -> Single bin           (1 LED)
 *     Col 3 -> Single bin           (1 LED)
 *   3 rows x 5 LEDs = 15 LEDs per layer
 *   3 layers x 15 LEDs = 45 addressable WS2812B LEDs total (index 0..44)
 */
#define LED_SLOTS_PER_ROW (MAX_SUBSECTIONS + (GRID_COLS - 1)) /* 3 + 2 = 5 */
#define LED_SLOTS_PER_LAYER (GRID_ROWS * LED_SLOTS_PER_ROW)   /* 15 */
#define LED_SLOT_COUNT (GRID_LAYERS * LED_SLOTS_PER_LAYER)    /* 45 */

#define LED_MAX_OVERRIDES 64
#define LED_DEFAULT_LOW_THRESHOLD 25

typedef struct {
	uint8_t r;
	uint8_t g;
	uint8_t b;
} LedRGB;

typedef enum {
	SLOT_LED_EMPTY = 0,
	SLOT_LED_OK,
	SLOT_LED_LOW_STOCK,
	SLOT_LED_OUT_OF_STOCK,
	SLOT_LED_SELECTED,
	SLOT_LED_SELECTED_LOW
} SlotLedStatus;

typedef struct {
	char comp_name[64];
	int threshold;
} LowStockOverride;

typedef struct {
	int default_threshold;
	uint8_t brightness;      /* 0..255 (default 64 = ~25% for safe 5V current across 45 LEDs) */
	bool show_ok_green;      /* if false, OK slots stay off unless selected or low */
	bool serpentine_wiring;  /* true = zig-zag rows/layers; false = left-to-right raster */
	char spi_device[64];     /* default "/dev/spidev0.0" (GPIO 10 / Physical Pin 19) */
	char cfg_path[256];

	LowStockOverride overrides[LED_MAX_OVERRIDES];
	int override_count;
} LedConfig;

typedef struct {
	LedConfig cfg;
	LedRGB pixels[LED_SLOT_COUNT];
	SlotLedStatus status[GRID_LAYERS][GRID_ROWS][GRID_COLS][MAX_SUBSECTIONS];

	int spi_fd;
	bool hardware_active;

	bool test_mode;
	int test_index;
} LedController;

void led_controller_init(LedController *ctrl, const char *cfg_path);
void led_controller_shutdown(LedController *ctrl);

int led_config_load(LedConfig *cfg);
int led_config_save(const LedConfig *cfg);

int led_get_component_threshold(const LedConfig *cfg, const Component *comp);
void led_set_component_threshold(LedConfig *cfg, const char *comp_name, int threshold);
bool led_is_component_low(const LedConfig *cfg, const Component *comp);

/* Maps 1-based (col, row, layer, sub) to 0..44 strip index */
int led_slot_index(const LedConfig *cfg, int col, int row, int layer, int sub);

/* Recomputes all 45 per-slot LED colors and pushes frame over SPI if hardware is connected */
void led_controller_update(LedController *ctrl, const StorageDB *db,
                           int sel_col, int sel_row, int sel_layer, int sel_sub,
                           float time_sec);

LedRGB led_controller_get_slot_rgb(const LedController *ctrl,
                                   int col, int row, int layer, int sub);
SlotLedStatus led_controller_get_slot_status(const LedController *ctrl,
                                            int col, int row, int layer, int sub);

int led_count_low_stock_items(const LedConfig *cfg, const StorageDB *db);

#endif /* LED_DRIVER_H */
