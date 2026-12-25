#ifndef STORAGE_STATIC_H
#define STORAGE_STATIC_H

#include <stddef.h>
#include <stdint.h>

#define PICO_GRID_COLS 3
#define PICO_GRID_ROWS 3
#define PICO_GRID_LAYERS 3
#define PICO_MAX_SUBS 3

/* Fixed-size pools: deterministic RAM usage (~5 KB) with zero malloc/free */
#define PICO_MAX_ITEMS 64
#define PICO_STR_LEN 28

typedef struct {
	uint8_t used;
	char category[PICO_STR_LEN];
	char name[PICO_STR_LEN];
	int32_t quantity;
	char unit[16];
	uint8_t col;       /* 1..3 */
	uint8_t row;       /* 1..3 */
	uint8_t layer;     /* 1..3 */
	uint8_t sub;       /* 1..3 */
	uint8_t sub_total; /* 3 in col 1, 1 otherwise */
} PicoItem;

typedef struct {
	uint8_t sub_count;
	int8_t slot_item[PICO_MAX_SUBS]; /* index into items[], or -1 if empty */
} PicoCell;

typedef struct {
	PicoItem items[PICO_MAX_ITEMS];
	int item_count;
	PicoCell grid[PICO_GRID_LAYERS][PICO_GRID_ROWS][PICO_GRID_COLS];
} PicoStorage;

void pico_storage_init(PicoStorage *st);
void pico_storage_rebuild_grid(PicoStorage *st);
int pico_storage_parse_csv(PicoStorage *st, const char *csv_text);
size_t pico_storage_format_csv(const PicoStorage *st, char *out_buf, size_t out_size);

void pico_storage_load_demo(PicoStorage *st);
void pico_storage_count_usage(const PicoStorage *st, int *bins_used,
                              int *slots_used, int *slots_total);
const char *pico_layer_label(int layer);
int pico_str_contains_ci(const char *haystack, const char *needle);

#endif /* STORAGE_STATIC_H */
