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
 *
 * All LEDs use a uniform electric-blue color; stock count is communicated
 * via distinct flashing patterns:
 *   - Empty / Unassigned        : OFF
 *   - Healthy (> low_thr)       : SOLID steady ON (when show_ok_steady is enabled)
 *   - Low (crit < qty <= low)   : SLOW BLINK (0.6s on / 0.6s off)
 *   - Critical (0 < qty <= crit): DOUBLE FLASH (2x quick pulses + pause)
 *   - Out of Stock (qty == 0)   : RAPID FLASH (fast 5 Hz strobe)
 */
#define LED_SLOTS_PER_ROW (MAX_SUBSECTIONS + (GRID_COLS - 1)) /* 5 */
#define LED_SLOTS_PER_LAYER (GRID_ROWS * LED_SLOTS_PER_ROW)   /* 15 */
#define LED_SLOT_COUNT (GRID_LAYERS * LED_SLOTS_PER_LAYER)    /* 45 */

#define LED_MAX_OVERRIDES 64
#define LED_DEFAULT_LOW_THRESHOLD 25
#define LED_DEFAULT_CRIT_THRESHOLD 12

typedef struct {
	uint8_t r;
	uint8_t g;
	uint8_t b;
} LedRGB;

typedef enum {
	FLASH_OFF = 0,          /* Empty slot (unassigned) */
	FLASH_SOLID,            /* Healthy stock (> low threshold) */
	FLASH_SLOW_BLINK,       /* Low stock (crit < qty <= low) */
	FLASH_DOUBLE_PULSE,     /* Critical stock (0 < qty <= crit) */
	FLASH_RAPID_STROBE      /* Out of stock (qty == 0) */
} StockFlashPattern;

typedef struct {
	char comp_name[64];
	int low_threshold;
	int crit_threshold;
} LowStockOverride;

typedef struct {
	int default_threshold;      /* Global Low threshold (Slow Blink) */
	int default_crit_threshold; /* Global Critical threshold (2x Flash) */
	uint8_t brightness;         /* 0..255 (default 64 = ~25%) */
	bool show_ok_steady;        /* true = healthy stocked slots stay solid ON */
	bool serpentine_wiring;     /* true = zig-zag rows/layers; false = raster */
	char spi_device[64];        /* default "/dev/spidev0.0" (GPIO 10 / Pin 19) */
	char cfg_path[256];

	LowStockOverride overrides[LED_MAX_OVERRIDES];
	int override_count;
} LedConfig;

typedef struct {
	LedConfig cfg;
	LedRGB pixels[LED_SLOT_COUNT];
	StockFlashPattern pattern[GRID_LAYERS][GRID_ROWS][GRID_COLS][MAX_SUBSECTIONS];
	float slot_intensity[GRID_LAYERS][GRID_ROWS][GRID_COLS][MAX_SUBSECTIONS]; /* 0.0..1.0 */

	int spi_fd;
	bool hardware_active;

	bool test_mode;
	int test_index;
} LedController;

void led_controller_init(LedController *ctrl, const char *cfg_path);
void led_controller_shutdown(LedController *ctrl);

int led_config_load(LedConfig *cfg);
int led_config_save(const LedConfig *cfg);

/* Global threshold setters (keep crit <= low automatically) */
void led_set_global_low_threshold(LedConfig *cfg, int low_thr);
void led_set_global_crit_threshold(LedConfig *cfg, int crit_thr);

/* Per-component threshold getters/setters & override helpers */
int led_get_component_threshold(const LedConfig *cfg, const Component *comp);
int led_get_component_crit_threshold(const LedConfig *cfg, const Component *comp);
bool led_has_component_override(const LedConfig *cfg, const Component *comp);
void led_set_component_thresholds(LedConfig *cfg, const char *comp_name,
                                  int low_thr, int crit_thr);
void led_set_component_threshold(LedConfig *cfg, const char *comp_name, int low_thr);
void led_clear_component_override(LedConfig *cfg, const char *comp_name);

bool led_is_component_low(const LedConfig *cfg, const Component *comp);

StockFlashPattern led_get_component_pattern(const LedConfig *cfg, const Component *comp);
const char *led_pattern_name(StockFlashPattern pat);

float led_eval_pattern_intensity(StockFlashPattern pat, float time_sec, bool show_ok_steady);

int led_slot_index(const LedConfig *cfg, int col, int row, int layer, int sub);

void led_controller_update(LedController *ctrl, const StorageDB *db,
                           int sel_col, int sel_row, int sel_layer, int sel_sub,
                           float time_sec, bool sleeping);

LedRGB led_controller_get_slot_rgb(const LedController *ctrl,
                                   int col, int row, int layer, int sub);
StockFlashPattern led_controller_get_slot_pattern(const LedController *ctrl,
                                                  int col, int row, int layer, int sub);
float led_controller_get_slot_intensity(const LedController *ctrl,
                                        int col, int row, int layer, int sub);

int led_count_low_stock_items(const LedConfig *cfg, const StorageDB *db);

#endif /* LED_DRIVER_H */
