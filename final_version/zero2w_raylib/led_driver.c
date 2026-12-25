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
 * WS2812B over Raspberry Pi SPI0 MOSI (GPIO 10, physical pin 19):
 *   At 2.4 MHz SPI clock, each SPI bit is ~417 ns.
 *   1 WS2812B bit -> 3 SPI bits: '0' = 0b100, '1' = 0b110.
 *   45 LEDs * 3 colors * 3 SPI bytes = 405 bytes + 96 reset zero bytes (>300us LOW).
 */
#define WS2812_SPI_SPEED_HZ 2400000u
#define WS2812_RESET_BYTES 96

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

		/* WS2812B expects GRB byte order */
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
	cfg->brightness = 64;
	cfg->show_ok_green = false;
	cfg->serpentine_wiring = true;
	snprintf(cfg->spi_device, sizeof(cfg->spi_device), "%s", "/dev/spidev0.0");
	snprintf(cfg->cfg_path, sizeof(cfg->cfg_path), "%s",
	         (cfg_path && cfg_path[0]) ? cfg_path : "led_config.cfg");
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
			int v = atoi(val);
			if (v >= 0 && v <= 100000) cfg->default_threshold = v;
		} else if (strcmp(key, "brightness") == 0) {
			int v = atoi(val);
			if (v < 8) v = 8;
			if (v > 255) v = 255;
			cfg->brightness = (uint8_t)v;
		} else if (strcmp(key, "show_ok_green") == 0) {
			cfg->show_ok_green = (atoi(val) != 0);
		} else if (strcmp(key, "serpentine_wiring") == 0) {
			cfg->serpentine_wiring = (atoi(val) != 0);
		} else if (strcmp(key, "spi_device") == 0) {
			snprintf(cfg->spi_device, sizeof(cfg->spi_device), "%s", val);
		} else if (strncmp(key, "item:", 5) == 0) {
			led_set_component_threshold(cfg, key + 5, atoi(val));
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

	fprintf(f, "# LED & Low-Stock Config (45 per-slot WS2812B LEDs on Pi Zero 2 W GPIO 10)\n");
	fprintf(f, "default_threshold=%d\n", cfg->default_threshold);
	fprintf(f, "brightness=%u\n", (unsigned)cfg->brightness);
	fprintf(f, "show_ok_green=%d\n", cfg->show_ok_green ? 1 : 0);
	fprintf(f, "serpentine_wiring=%d\n", cfg->serpentine_wiring ? 1 : 0);
	fprintf(f, "spi_device=%s\n", cfg->spi_device);

	for (int i = 0; i < cfg->override_count; i++) {
		fprintf(f, "item:%s=%d\n", cfg->overrides[i].comp_name,
		        cfg->overrides[i].threshold);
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

int led_get_component_threshold(const LedConfig *cfg, const Component *comp)
{
	if (!comp) return cfg->default_threshold;
	for (int i = 0; i < cfg->override_count; i++) {
		if (strcmp(cfg->overrides[i].comp_name, comp->name) == 0) {
			return cfg->overrides[i].threshold;
		}
	}
	return cfg->default_threshold;
}

void led_set_component_threshold(LedConfig *cfg, const char *comp_name, int threshold)
{
	if (!comp_name || !comp_name[0]) return;
	if (threshold < 0) threshold = 0;

	for (int i = 0; i < cfg->override_count; i++) {
		if (strcmp(cfg->overrides[i].comp_name, comp_name) == 0) {
			cfg->overrides[i].threshold = threshold;
			return;
		}
	}
	if (cfg->override_count < LED_MAX_OVERRIDES) {
		snprintf(cfg->overrides[cfg->override_count].comp_name,
		         sizeof(cfg->overrides[cfg->override_count].comp_name),
		         "%s", comp_name);
		cfg->overrides[cfg->override_count].threshold = threshold;
		cfg->override_count++;
	}
}

bool led_is_component_low(const LedConfig *cfg, const Component *comp)
{
	if (!comp) return false;
	return comp->quantity <= led_get_component_threshold(cfg, comp);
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

	/* Horizontal slot position within row (0..4): Col1 Sub1..3 -> 0..2, Col2 -> 3, Col3 -> 4 */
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

void led_controller_update(LedController *ctrl, const StorageDB *db,
                           int sel_col, int sel_row, int sel_layer, int sel_sub,
                           float time_sec)
{
	memset(ctrl->pixels, 0, sizeof(ctrl->pixels));

	/* Diagnostic chase: lights one slot at a time in strip order 0..44 */
	if (ctrl->test_mode) {
		int active_idx = ((int)(time_sec * 8.0f)) % LED_SLOT_COUNT;
		ctrl->test_index = active_idx;
		for (int l = 1; l <= GRID_LAYERS; l++) {
			for (int r = 1; r <= GRID_ROWS; r++) {
				for (int c = 1; c <= GRID_COLS; c++) {
					int subs = storage_cell_max_subsections(c);
					for (int s = 1; s <= subs; s++) {
						int idx = led_slot_index(&ctrl->cfg, c, r, l, s);
						if (idx == active_idx) {
							ctrl->pixels[idx] = (LedRGB){ 0, 220, 255 };
							ctrl->status[l - 1][r - 1][c - 1][s - 1] = SLOT_LED_SELECTED;
						} else {
							ctrl->pixels[idx] = (LedRGB){ 8, 12, 18 };
							ctrl->status[l - 1][r - 1][c - 1][s - 1] = SLOT_LED_EMPTY;
						}
					}
				}
			}
		}
		spi_push_frame(ctrl);
		return;
	}

	float pulse = 0.675f + 0.325f * sinf(time_sec * 4.5f);
	bool fast_blink = ((int)(time_sec * 5.0f) % 2) == 0;
	bool alt_sel = ((int)(time_sec * 2.5f) % 2) == 0;

	for (int l = 1; l <= GRID_LAYERS; l++) {
		for (int r = 1; r <= GRID_ROWS; r++) {
			for (int c = 1; c <= GRID_COLS; c++) {
				const StorageCell *cell = &db->grid[l - 1][r - 1][c - 1];
				for (int s = 1; s <= cell->sub_count; s++) {
					const Component *comp = cell->slots[s - 1];
					bool is_sel = (c == sel_col && r == sel_row &&
					               l == sel_layer && s == sel_sub);
					bool is_zero = (comp != NULL && comp->quantity <= 0);
					bool is_low = (comp != NULL && led_is_component_low(&ctrl->cfg, comp));

					SlotLedStatus st = SLOT_LED_EMPTY;
					LedRGB rgb = { 0, 0, 0 };

					if (is_sel && is_low) {
						st = SLOT_LED_SELECTED_LOW;
						rgb = alt_sel ? (LedRGB){ 255, 200, 40 } : (LedRGB){ 255, 28, 28 };
					} else if (is_sel) {
						st = SLOT_LED_SELECTED;
						rgb = (LedRGB){ 255, 200, 40 }; /* Locator gold */
					} else if (is_zero) {
						st = SLOT_LED_OUT_OF_STOCK;
						rgb = fast_blink ? (LedRGB){ 255, 20, 20 } : (LedRGB){ 35, 0, 0 };
					} else if (is_low) {
						st = SLOT_LED_LOW_STOCK;
						rgb = (LedRGB){ (uint8_t)(255.0f * pulse), 22, 18 };
					} else if (comp != NULL) {
						st = SLOT_LED_OK;
						if (ctrl->cfg.show_ok_green) {
							rgb = (LedRGB){ 18, 120, 48 };
						}
					}

					ctrl->status[l - 1][r - 1][c - 1][s - 1] = st;
					int idx = led_slot_index(&ctrl->cfg, c, r, l, s);
					ctrl->pixels[idx] = rgb;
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

SlotLedStatus led_controller_get_slot_status(const LedController *ctrl,
                                            int col, int row, int layer, int sub)
{
	if (!storage_is_valid_coord(col, row, layer)) {
		return SLOT_LED_EMPTY;
	}
	int max_s = storage_cell_max_subsections(col);
	if (sub < 1 || sub > max_s) sub = 1;
	return ctrl->status[layer - 1][row - 1][col - 1][sub - 1];
}
