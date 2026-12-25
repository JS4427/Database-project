#include "led_driver.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <fcntl.h>
#include <linux/spi/spidev.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

/*
 * WS2812B over Raspberry Pi SPI0 MOSI (GPIO 10, physical pin 19) at 2.4 MHz.
 * Uniform electric-blue LED color matching the blue/black app theme;
 * flashing patterns indicate stock count.
 */
#define WS2812_SPI_SPEED_HZ 2400000u
#define WS2812_RESET_BYTES 96

#define UNIFORM_LED_R 36u
#define UNIFORM_LED_G 168u
#define UNIFORM_LED_B 255u

static void encode_ws2812_byte(uint8_t val, uint8_t out3[3])
{
	uint32_t bits24 = 0;
	for (int i = 7; i >= 0; i--) {
		bits24 <<= 3;
		bits24 |= (val & (1u << i)) ? 0x6u : 0x4u;
	}
	out3[0] = (uint8_t)((bits24 >> 16) & 0xFFu);
	out3[1] = (uint8_t)((bits24 >> 8) & 0xFFu);
	out3[2] = (uint8_t)(bits24 & 0xFFu);
}

static void spi_try_open(LedController *ctrl)
{
	ctrl->spi_fd = -1;
	ctrl->hardware_active = false;

#if defined(__linux__)
	if (ctrl->cfg.spi_device[0] == '\0') {
		return;
	}
	int fd = open(ctrl->cfg.spi_device, O_WRONLY);
	if (fd < 0) {
		return;
	}
	uint8_t mode = SPI_MODE_0;
	uint8_t bpw = 8;
	uint32_t speed = WS2812_SPI_SPEED_HZ;
	if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0 ||
	    ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bpw) < 0 ||
	    ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0) {
		close(fd);
		return;
	}
	ctrl->spi_fd = fd;
	ctrl->hardware_active = true;
#else
	(void)ctrl;
#endif
}

static void spi_push_frame(LedController *ctrl)
{
#if defined(__linux__)
	if (!ctrl->hardware_active || ctrl->spi_fd < 0) {
		return;
	}

	uint8_t tx[LED_SLOT_COUNT * 9 + WS2812_RESET_BYTES];
	memset(tx, 0, sizeof(tx));

	uint8_t br = ctrl->cfg.brightness;
	size_t off = 0;
	for (int i = 0; i < LED_SLOT_COUNT; i++) {
		uint8_t r = (uint8_t)(((uint16_t)ctrl->pixels[i].r * br) / 255u);
		uint8_t g = (uint8_t)(((uint16_t)ctrl->pixels[i].g * br) / 255u);
		uint8_t b = (uint8_t)(((uint16_t)ctrl->pixels[i].b * br) / 255u);

		encode_ws2812_byte(g, &tx[off]); off += 3;
		encode_ws2812_byte(r, &tx[off]); off += 3;
		encode_ws2812_byte(b, &tx[off]); off += 3;
	}

	struct spi_ioc_transfer tr;
	memset(&tr, 0, sizeof(tr));
	tr.tx_buf = (unsigned long)tx;
	tr.len = (uint32_t)sizeof(tx);
	tr.speed_hz = WS2812_SPI_SPEED_HZ;
	tr.bits_per_word = 8;

	(void)ioctl(ctrl->spi_fd, SPI_IOC_MESSAGE(1), &tr);
#else
	(void)ctrl;
#endif
}

static void set_config_defaults(LedConfig *cfg, const char *cfg_path)
{
	memset(cfg, 0, sizeof(*cfg));
	cfg->default_threshold = LED_DEFAULT_LOW_THRESHOLD;
	cfg->default_crit_threshold = LED_DEFAULT_CRIT_THRESHOLD;
	cfg->brightness = 64;
	cfg->show_ok_steady = true;
	cfg->serpentine_wiring = true;
	snprintf(cfg->spi_device, sizeof(cfg->spi_device), "%s", "/dev/spidev0.0");
	snprintf(cfg->cfg_path, sizeof(cfg->cfg_path), "%s",
	         (cfg_path && cfg_path[0]) ? cfg_path : "led_config.cfg");
}

void led_set_global_low_threshold(LedConfig *cfg, int low_thr)
{
	if (low_thr < 0) low_thr = 0;
	if (low_thr > 100000) low_thr = 100000;
	cfg->default_threshold = low_thr;
	if (cfg->default_crit_threshold > cfg->default_threshold) {
		cfg->default_crit_threshold = cfg->default_threshold;
	}
}

void led_set_global_crit_threshold(LedConfig *cfg, int crit_thr)
{
	if (crit_thr < 0) crit_thr = 0;
	if (crit_thr > cfg->default_threshold) crit_thr = cfg->default_threshold;
	cfg->default_crit_threshold = crit_thr;
}

int led_config_load(LedConfig *cfg)
{
	FILE *f = fopen(cfg->cfg_path, "r");
	if (!f) {
		return 0;
	}

	char line[256];
	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '\0' || line[0] == '#') continue;

		char *eq = strchr(line, '=');
		if (!eq) continue;
		*eq = '\0';
		char *key = line;
		char *val = eq + 1;

		if (strcmp(key, "default_threshold") == 0) {
			led_set_global_low_threshold(cfg, atoi(val));
		} else if (strcmp(key, "default_crit_threshold") == 0) {
			led_set_global_crit_threshold(cfg, atoi(val));
		} else if (strcmp(key, "brightness") == 0) {
			int v = atoi(val);
			if (v < 8) v = 8;
			if (v > 255) v = 255;
			cfg->brightness = (uint8_t)v;
		} else if (strcmp(key, "show_ok_steady") == 0 || strcmp(key, "show_ok_green") == 0) {
			cfg->show_ok_steady = (atoi(val) != 0);
		} else if (strcmp(key, "serpentine_wiring") == 0) {
			cfg->serpentine_wiring = (atoi(val) != 0);
		} else if (strcmp(key, "spi_device") == 0) {
			snprintf(cfg->spi_device, sizeof(cfg->spi_device), "%s", val);
		} else if (strncmp(key, "item:", 5) == 0) {
			char *comma = strchr(val, ',');
			if (comma != NULL) {
				*comma = '\0';
				led_set_component_thresholds(cfg, key + 5, atoi(val), atoi(comma + 1));
			} else {
				int low = atoi(val);
				led_set_component_thresholds(cfg, key + 5, low, low / 2);
			}
		}
	}

	fclose(f);
	return 1;
}

int led_config_save(const LedConfig *cfg)
{
	FILE *f = fopen(cfg->cfg_path, "w");
	if (!f) {
		return 0;
	}

	fprintf(f, "# Blue LED & Stock Flash-Pattern Config (45 per-slot LEDs on GPIO 10)\n");
	fprintf(f, "default_threshold=%d\n", cfg->default_threshold);
	fprintf(f, "default_crit_threshold=%d\n", cfg->default_crit_threshold);
	fprintf(f, "brightness=%u\n", (unsigned)cfg->brightness);
	fprintf(f, "show_ok_steady=%d\n", cfg->show_ok_steady ? 1 : 0);
	fprintf(f, "serpentine_wiring=%d\n", cfg->serpentine_wiring ? 1 : 0);
	fprintf(f, "spi_device=%s\n", cfg->spi_device);

	for (int i = 0; i < cfg->override_count; i++) {
		fprintf(f, "item:%s=%d,%d\n", cfg->overrides[i].comp_name,
		        cfg->overrides[i].low_threshold,
		        cfg->overrides[i].crit_threshold);
	}

	fclose(f);
	return 1;
}

void led_controller_init(LedController *ctrl, const char *cfg_path)
{
	memset(ctrl, 0, sizeof(*ctrl));
	set_config_defaults(&ctrl->cfg, cfg_path);
	led_config_load(&ctrl->cfg);
	spi_try_open(ctrl);
}

void led_controller_shutdown(LedController *ctrl)
{
	memset(ctrl->pixels, 0, sizeof(ctrl->pixels));
	spi_push_frame(ctrl);
#if defined(__linux__)
	if (ctrl->spi_fd >= 0) {
		close(ctrl->spi_fd);
		ctrl->spi_fd = -1;
	}
#endif
	ctrl->hardware_active = false;
}

bool led_has_component_override(const LedConfig *cfg, const Component *comp)
{
	if (!comp) return false;
	for (int i = 0; i < cfg->override_count; i++) {
		if (strcmp(cfg->overrides[i].comp_name, comp->name) == 0) {
			return true;
		}
	}
	return false;
}

int led_get_component_threshold(const LedConfig *cfg, const Component *comp)
{
	if (!comp) return cfg->default_threshold;
	for (int i = 0; i < cfg->override_count; i++) {
		if (strcmp(cfg->overrides[i].comp_name, comp->name) == 0) {
			return cfg->overrides[i].low_threshold;
		}
	}
	return cfg->default_threshold;
}

int led_get_component_crit_threshold(const LedConfig *cfg, const Component *comp)
{
	if (!comp) return cfg->default_crit_threshold;
	for (int i = 0; i < cfg->override_count; i++) {
		if (strcmp(cfg->overrides[i].comp_name, comp->name) == 0) {
			return cfg->overrides[i].crit_threshold;
		}
	}
	return cfg->default_crit_threshold;
}

void led_set_component_thresholds(LedConfig *cfg, const char *comp_name,
                                  int low_thr, int crit_thr)
{
	if (!comp_name || !comp_name[0]) return;
	if (low_thr < 0) low_thr = 0;
	if (low_thr > 100000) low_thr = 100000;
	if (crit_thr < 0) crit_thr = 0;
	if (crit_thr > low_thr) crit_thr = low_thr;

	for (int i = 0; i < cfg->override_count; i++) {
		if (strcmp(cfg->overrides[i].comp_name, comp_name) == 0) {
			cfg->overrides[i].low_threshold = low_thr;
			cfg->overrides[i].crit_threshold = crit_thr;
			return;
		}
	}
	if (cfg->override_count < LED_MAX_OVERRIDES) {
		snprintf(cfg->overrides[cfg->override_count].comp_name,
		         sizeof(cfg->overrides[cfg->override_count].comp_name),
		         "%s", comp_name);
		cfg->overrides[cfg->override_count].low_threshold = low_thr;
		cfg->overrides[cfg->override_count].crit_threshold = crit_thr;
		cfg->override_count++;
	}
}

void led_set_component_threshold(LedConfig *cfg, const char *comp_name, int low_thr)
{
	int cur_crit = cfg->default_crit_threshold;
	for (int i = 0; i < cfg->override_count; i++) {
		if (strcmp(cfg->overrides[i].comp_name, comp_name) == 0) {
			cur_crit = cfg->overrides[i].crit_threshold;
			break;
		}
	}
	if (cur_crit > low_thr) cur_crit = low_thr;
	led_set_component_thresholds(cfg, comp_name, low_thr, cur_crit);
}

void led_clear_component_override(LedConfig *cfg, const char *comp_name)
{
	if (!comp_name || !comp_name[0]) return;
	for (int i = 0; i < cfg->override_count; i++) {
		if (strcmp(cfg->overrides[i].comp_name, comp_name) == 0) {
			for (int j = i; j + 1 < cfg->override_count; j++) {
				cfg->overrides[j] = cfg->overrides[j + 1];
			}
			cfg->override_count--;
			return;
		}
	}
}

bool led_is_component_low(const LedConfig *cfg, const Component *comp)
{
	if (!comp) return false;
	return comp->quantity <= led_get_component_threshold(cfg, comp);
}

StockFlashPattern led_get_component_pattern(const LedConfig *cfg, const Component *comp)
{
	if (!comp) return FLASH_OFF;
	int low_thr = led_get_component_threshold(cfg, comp);
	int crit_thr = led_get_component_crit_threshold(cfg, comp);
	if (comp->quantity <= 0) {
		return FLASH_RAPID_STROBE;
	}
	if (crit_thr > 0 && comp->quantity <= crit_thr) {
		return FLASH_DOUBLE_PULSE;
	}
	if (comp->quantity <= low_thr) {
		return FLASH_SLOW_BLINK;
	}
	return FLASH_SOLID;
}

const char *led_pattern_name(StockFlashPattern pat)
{
	switch (pat) {
	case FLASH_OFF:          return "OFF (Empty)";
	case FLASH_SOLID:        return "SOLID (OK)";
	case FLASH_SLOW_BLINK:   return "SLOW BLINK (Low)";
	case FLASH_DOUBLE_PULSE: return "2x FLASH (Crit)";
	case FLASH_RAPID_STROBE: return "RAPID FLASH (0!)";
	default:                 return "OFF";
	}
}

float led_eval_pattern_intensity(StockFlashPattern pat, float time_sec, bool show_ok_steady)
{
	if (time_sec < 0.0f) time_sec = 0.0f;
	switch (pat) {
	case FLASH_OFF:
		return 0.0f;
	case FLASH_SOLID:
		return show_ok_steady ? 0.55f : 0.0f;
	case FLASH_SLOW_BLINK: {
		float t = fmodf(time_sec, 1.2f);
		return (t < 0.6f) ? 1.0f : 0.0f;
	}
	case FLASH_DOUBLE_PULSE: {
		float t = fmodf(time_sec, 1.2f);
		if (t < 0.14f) return 1.0f;
		if (t >= 0.26f && t < 0.40f) return 1.0f;
		return 0.0f;
	}
	case FLASH_RAPID_STROBE: {
		float t = fmodf(time_sec, 0.20f);
		return (t < 0.10f) ? 1.0f : 0.0f;
	}
	default:
		return 0.0f;
	}
}

int led_count_low_stock_items(const LedConfig *cfg, const StorageDB *db)
{
	int count = 0;
	for (const ComponentCategory *cat = db->catalog; cat != NULL; cat = cat->next) {
		for (const Component *c = cat->components; c != NULL; c = c->next) {
			if (led_is_component_low(cfg, c)) {
				count++;
			}
		}
	}
	return count;
}

int led_slot_index(const LedConfig *cfg, int col, int row, int layer, int sub)
{
	int l = layer - 1;
	int r = row - 1;
	if (l < 0 || l >= GRID_LAYERS || r < 0 || r >= GRID_ROWS ||
	    col < 1 || col > GRID_COLS) {
		return 0;
	}

	int x_slot = 0;
	if (col == 1) {
		if (sub < 1) sub = 1;
		if (sub > MAX_SUBSECTIONS) sub = MAX_SUBSECTIONS;
		x_slot = sub - 1;
	} else {
		x_slot = MAX_SUBSECTIONS + (col - 2);
	}

	int row_in_layer = (cfg->serpentine_wiring && (l % 2 == 1))
	                       ? (GRID_ROWS - 1 - r)
	                       : r;
	int global_row = l * GRID_ROWS + row_in_layer;
	int slot_in_row = (cfg->serpentine_wiring && (global_row % 2 == 1))
	                      ? (LED_SLOTS_PER_ROW - 1 - x_slot)
	                      : x_slot;

	return global_row * LED_SLOTS_PER_ROW + slot_in_row;
}

static LedRGB scale_uniform_rgb(float intensity)
{
	if (intensity <= 0.0f) {
		return (LedRGB){ 0, 0, 0 };
	}
	if (intensity > 1.0f) intensity = 1.0f;
	return (LedRGB){
		(uint8_t)((float)UNIFORM_LED_R * intensity),
		(uint8_t)((float)UNIFORM_LED_G * intensity),
		(uint8_t)((float)UNIFORM_LED_B * intensity)
	};
}

void led_controller_update(LedController *ctrl, const StorageDB *db,
                           int sel_col, int sel_row, int sel_layer, int sel_sub,
                           float time_sec, bool sleeping)
{
	memset(ctrl->pixels, 0, sizeof(ctrl->pixels));

	if (ctrl->test_mode && !sleeping) {
		int active_idx = ((int)(time_sec * 8.0f)) % LED_SLOT_COUNT;
		ctrl->test_index = active_idx;
		for (int l = 1; l <= GRID_LAYERS; l++) {
			for (int r = 1; r <= GRID_ROWS; r++) {
				for (int c = 1; c <= GRID_COLS; c++) {
					int subs = storage_cell_max_subsections(c);
					for (int s = 1; s <= subs; s++) {
						int idx = led_slot_index(&ctrl->cfg, c, r, l, s);
						float inten = (idx == active_idx) ? 1.0f : 0.0f;
						ctrl->pixels[idx] = scale_uniform_rgb(inten);
						ctrl->pattern[l - 1][r - 1][c - 1][s - 1] =
						    (idx == active_idx) ? FLASH_SOLID : FLASH_OFF;
						ctrl->slot_intensity[l - 1][r - 1][c - 1][s - 1] = inten;
					}
				}
			}
		}
		spi_push_frame(ctrl);
		return;
	}

	for (int l = 1; l <= GRID_LAYERS; l++) {
		for (int r = 1; r <= GRID_ROWS; r++) {
			for (int c = 1; c <= GRID_COLS; c++) {
				const StorageCell *cell = &db->grid[l - 1][r - 1][c - 1];
				for (int s = 1; s <= cell->sub_count; s++) {
					const Component *comp = cell->slots[s - 1];
					bool is_sel = (c == sel_col && r == sel_row &&
					               l == sel_layer && s == sel_sub);

					StockFlashPattern pat = led_get_component_pattern(&ctrl->cfg, comp);
					float inten = 0.0f;

					if (sleeping) {
						/* In sleep mode, turn off steady/selected LEDs; keep only low-stock alert flashes */
						if (pat == FLASH_SLOW_BLINK || pat == FLASH_DOUBLE_PULSE ||
						    pat == FLASH_RAPID_STROBE) {
							inten = led_eval_pattern_intensity(pat, time_sec, false) * 0.55f;
						}
					} else {
						inten = led_eval_pattern_intensity(pat, time_sec, ctrl->cfg.show_ok_steady);
						if (is_sel && (pat == FLASH_SOLID || pat == FLASH_OFF)) {
							inten = 1.0f;
						}
					}

					ctrl->pattern[l - 1][r - 1][c - 1][s - 1] = pat;
					ctrl->slot_intensity[l - 1][r - 1][c - 1][s - 1] = inten;
					int idx = led_slot_index(&ctrl->cfg, c, r, l, s);
					ctrl->pixels[idx] = scale_uniform_rgb(inten);
				}
			}
		}
	}

	spi_push_frame(ctrl);
}

LedRGB led_controller_get_slot_rgb(const LedController *ctrl,
                                   int col, int row, int layer, int sub)
{
	int idx = led_slot_index(&ctrl->cfg, col, row, layer, sub);
	return ctrl->pixels[idx];
}

StockFlashPattern led_controller_get_slot_pattern(const LedController *ctrl,
                                                  int col, int row, int layer, int sub)
{
	if (!storage_is_valid_coord(col, row, layer)) {
		return FLASH_OFF;
	}
	int max_s = storage_cell_max_subsections(col);
	if (sub < 1 || sub > max_s) sub = 1;
	return ctrl->pattern[layer - 1][row - 1][col - 1][sub - 1];
}

float led_controller_get_slot_intensity(const LedController *ctrl,
                                        int col, int row, int layer, int sub)
{
	if (!storage_is_valid_coord(col, row, layer)) {
		return 0.0f;
	}
	int max_s = storage_cell_max_subsections(col);
	if (sub < 1 || sub > max_s) sub = 1;
	return ctrl->slot_intensity[layer - 1][row - 1][col - 1][sub - 1];
}
