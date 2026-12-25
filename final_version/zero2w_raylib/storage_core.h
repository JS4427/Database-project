#ifndef STORAGE_CORE_H
#define STORAGE_CORE_H

#include <stddef.h>

#define GRID_COLS 3
#define GRID_ROWS 3
#define GRID_LAYERS 3
#define MAX_SUBSECTIONS 3
#define STORAGE_LINE_BUF_SIZE 256

typedef struct component {
	struct component *next;
	char *name;
	int quantity;
	char *unit;
	int grid_col;    /* 1..GRID_COLS, or 0 if unassigned */
	int grid_row;    /* 1..GRID_ROWS, or 0 if unassigned */
	int grid_layer;  /* 1..GRID_LAYERS (1=bottom..3=top), or 0 if unassigned */
	int sub_section; /* 1..MAX_SUBSECTIONS, or 0 if unassigned */
	int sub_total;   /* MAX_SUBSECTIONS in col 1, 1 otherwise */
} Component;

typedef struct category {
	struct category *next;
	char *category_name;
	Component *components;
} ComponentCategory;

typedef struct {
	int sub_count;
	Component *slots[MAX_SUBSECTIONS];
} StorageCell;

typedef struct {
	ComponentCategory *catalog;
	StorageCell grid[GRID_LAYERS][GRID_ROWS][GRID_COLS];
	char db_path[256];
} StorageDB;

void storage_init(StorageDB *db, const char *db_path);
void storage_free(StorageDB *db);

int storage_load(StorageDB *db);
int storage_save(const StorageDB *db);
void storage_rebuild_grid(StorageDB *db);

int storage_cell_max_subsections(int col);
int storage_is_valid_coord(int col, int row, int layer);
const char *storage_layer_label(int layer);

ComponentCategory *storage_get_category(StorageDB *db, const char *name);
ComponentCategory *storage_add_category(StorageDB *db, const char *name);
Component *storage_add_component(ComponentCategory *cat, const char *name,
                                 int quantity, const char *unit);
const ComponentCategory *storage_find_category_of(const StorageDB *db,
                                                  const Component *target);

int storage_count_categories(const StorageDB *db);
int storage_count_components(const ComponentCategory *cat);
void storage_count_usage(const StorageDB *db, int *out_bins_used,
                         int *out_slots_used, int *out_slots_total);

int storage_find_next_free_slot(const StorageDB *db, const char *cat_name,
                                int *out_col, int *out_row, int *out_layer,
                                int *out_sub, int *out_sub_total);

/* Move component to (col, row, layer, sub). If occupied and replace_existing==0, returns 0. */
int storage_move_component(StorageDB *db, Component *comp,
                           int col, int row, int layer, int sub,
                           int replace_existing);

int storage_str_contains_ci(const char *haystack, const char *needle);

#endif /* STORAGE_CORE_H */
