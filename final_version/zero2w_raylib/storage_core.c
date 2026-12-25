#include "storage_core.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *copy_string(const char *s)
{
	size_t len = strlen(s) + 1;
	char *dup = malloc(len);
	if (dup == NULL) {
		fprintf(stderr, "Out of memory!\n");
		exit(10);
	}
	memcpy(dup, s, len);
	return dup;
}

static int parse_int_field(const char *s, int *out)
{
	if (s == NULL || s[0] == '\0') {
		return 0;
	}
	char *endptr = NULL;
	errno = 0;
	long val = strtol(s, &endptr, 10);
	if (errno != 0 || endptr == s || *endptr != '\0' ||
	    val < INT_MIN || val > INT_MAX) {
		return 0;
	}
	*out = (int)val;
	return 1;
}

int storage_str_contains_ci(const char *haystack, const char *needle)
{
	if (haystack == NULL || needle == NULL || needle[0] == '\0') {
		return 0;
	}
	size_t nlen = strlen(needle);
	for (size_t i = 0; haystack[i] != '\0'; i++) {
		size_t j = 0;
		while (j < nlen && haystack[i + j] != '\0' &&
		       tolower((unsigned char)haystack[i + j]) ==
		           tolower((unsigned char)needle[j])) {
			j++;
		}
		if (j == nlen) {
			return 1;
		}
	}
	return 0;
}

int storage_cell_max_subsections(int col)
{
	return (col == 1) ? MAX_SUBSECTIONS : 1;
}

int storage_is_valid_coord(int col, int row, int layer)
{
	return col >= 1 && col <= GRID_COLS &&
	       row >= 1 && row <= GRID_ROWS &&
	       layer >= 1 && layer <= GRID_LAYERS;
}

const char *storage_layer_label(int layer)
{
	switch (layer) {
	case 1: return "Bot";
	case 2: return "Mid";
	case 3: return "Top";
	default: return "?";
	}
}

static void init_grid_defaults(StorageDB *db)
{
	for (int l = 0; l < GRID_LAYERS; l++) {
		for (int r = 0; r < GRID_ROWS; r++) {
			for (int c = 0; c < GRID_COLS; c++) {
				db->grid[l][r][c].sub_count = storage_cell_max_subsections(c + 1);
				for (int s = 0; s < MAX_SUBSECTIONS; s++) {
					db->grid[l][r][c].slots[s] = NULL;
				}
			}
		}
	}
}

void storage_init(StorageDB *db, const char *db_path)
{
	memset(db, 0, sizeof(*db));
	snprintf(db->db_path, sizeof(db->db_path), "%s",
	         (db_path != NULL && db_path[0] != '\0') ? db_path : "../database.db");
	init_grid_defaults(db);
}

void storage_free(StorageDB *db)
{
	init_grid_defaults(db);
	ComponentCategory *cat = db->catalog;
	while (cat != NULL) {
		ComponentCategory *next_cat = cat->next;
		Component *comp = cat->components;
		while (comp != NULL) {
			Component *next_comp = comp->next;
			free(comp->name);
			free(comp->unit);
			free(comp);
			comp = next_comp;
		}
		free(cat->category_name);
		free(cat);
		cat = next_cat;
	}
	db->catalog = NULL;
}

ComponentCategory *storage_get_category(StorageDB *db, const char *name)
{
	for (ComponentCategory *cat = db->catalog; cat != NULL; cat = cat->next) {
		if (strcmp(name, cat->category_name) == 0) {
			return cat;
		}
	}
	return NULL;
}

ComponentCategory *storage_add_category(StorageDB *db, const char *name)
{
	ComponentCategory *new_cat = malloc(sizeof(ComponentCategory));
	if (new_cat == NULL) {
		fprintf(stderr, "Out of memory!\n");
		exit(10);
	}
	new_cat->category_name = copy_string(name);
	new_cat->components = NULL;
	new_cat->next = NULL;

	if (db->catalog == NULL) {
		db->catalog = new_cat;
	} else {
		ComponentCategory *tail = db->catalog;
		while (tail->next != NULL) {
			tail = tail->next;
		}
		tail->next = new_cat;
	}
	return new_cat;
}

Component *storage_add_component(ComponentCategory *cat, const char *name,
                                 int quantity, const char *unit)
{
	Component *new_comp = malloc(sizeof(Component));
	if (new_comp == NULL) {
		fprintf(stderr, "Out of memory!\n");
		exit(10);
	}
	new_comp->name = copy_string(name);
	new_comp->quantity = quantity;
	new_comp->unit = copy_string(unit);
	new_comp->grid_col = 0;
	new_comp->grid_row = 0;
	new_comp->grid_layer = 0;
	new_comp->sub_section = 0;
	new_comp->sub_total = 1;
	new_comp->next = NULL;

	if (cat->components == NULL) {
		cat->components = new_comp;
	} else {
		Component *tail = cat->components;
		while (tail->next != NULL) {
			tail = tail->next;
		}
		tail->next = new_comp;
	}
	return new_comp;
}

const ComponentCategory *storage_find_category_of(const StorageDB *db,
                                                  const Component *target)
{
	if (target == NULL) {
		return NULL;
	}
	for (const ComponentCategory *cat = db->catalog; cat != NULL; cat = cat->next) {
		for (const Component *comp = cat->components; comp != NULL; comp = comp->next) {
			if (comp == target) {
				return cat;
			}
		}
	}
	return NULL;
}

int storage_count_categories(const StorageDB *db)
{
	int count = 0;
	for (const ComponentCategory *cat = db->catalog; cat != NULL; cat = cat->next) {
		count++;
	}
	return count;
}

int storage_count_components(const ComponentCategory *cat)
{
	int count = 0;
	for (const Component *c = cat->components; c != NULL; c = c->next) {
		count++;
	}
	return count;
}

void storage_count_usage(const StorageDB *db, int *out_bins_used,
                         int *out_slots_used, int *out_slots_total)
{
	int bins_used = 0;
	int slots_used = 0;
	int slots_total = 0;

	for (int l = 0; l < GRID_LAYERS; l++) {
		for (int r = 0; r < GRID_ROWS; r++) {
			for (int c = 0; c < GRID_COLS; c++) {
				const StorageCell *cell = &db->grid[l][r][c];
				int used = 0;
				slots_total += cell->sub_count;
				for (int s = 0; s < cell->sub_count; s++) {
					if (cell->slots[s] != NULL) {
						used++;
					}
				}
				slots_used += used;
				if (used > 0) {
					bins_used++;
				}
			}
		}
	}

	if (out_bins_used) *out_bins_used = bins_used;
	if (out_slots_used) *out_slots_used = slots_used;
	if (out_slots_total) *out_slots_total = slots_total;
}

int storage_find_next_free_slot(const StorageDB *db, const char *cat_name,
                                int *out_col, int *out_row, int *out_layer,
                                int *out_sub, int *out_sub_total)
{
	int prefer_multi = storage_str_contains_ci(cat_name, "resistor");

	if (prefer_multi) {
		for (int l = 0; l < GRID_LAYERS; l++) {
			for (int r = 0; r < GRID_ROWS; r++) {
				const StorageCell *cell = &db->grid[l][r][0];
				for (int s = 0; s < cell->sub_count; s++) {
					if (cell->slots[s] == NULL) {
						*out_col = 1;
						*out_row = r + 1;
						*out_layer = l + 1;
						*out_sub = s + 1;
						*out_sub_total = cell->sub_count;
						return 1;
					}
				}
			}
		}
	}

	for (int pass = 0; pass < 2; pass++) {
		for (int l = 0; l < GRID_LAYERS; l++) {
			for (int r = 0; r < GRID_ROWS; r++) {
				for (int c = 0; c < GRID_COLS; c++) {
					const StorageCell *cell = &db->grid[l][r][c];
					if (pass == 0 && cell->sub_count > 1) {
						continue;
					}
					for (int s = 0; s < cell->sub_count; s++) {
						if (cell->slots[s] == NULL) {
							*out_col = c + 1;
							*out_row = r + 1;
							*out_layer = l + 1;
							*out_sub = s + 1;
							*out_sub_total = cell->sub_count;
							return 1;
						}
					}
				}
			}
		}
	}
	return 0;
}

void storage_rebuild_grid(StorageDB *db)
{
	init_grid_defaults(db);

	for (ComponentCategory *cat = db->catalog; cat != NULL; cat = cat->next) {
		for (Component *comp = cat->components; comp != NULL; comp = comp->next) {
			if (!storage_is_valid_coord(comp->grid_col, comp->grid_row, comp->grid_layer)) {
				continue;
			}
			int l = comp->grid_layer - 1;
			int r = comp->grid_row - 1;
			int c = comp->grid_col - 1;
			int max_subs = db->grid[l][r][c].sub_count;

			int sub = comp->sub_section;
			if (sub < 1 || sub > max_subs) {
				sub = 1;
			}

			if (db->grid[l][r][c].slots[sub - 1] == NULL) {
				db->grid[l][r][c].slots[sub - 1] = comp;
				comp->sub_section = sub;
				comp->sub_total = max_subs;
			} else {
				comp->grid_col = 0;
				comp->grid_row = 0;
				comp->grid_layer = 0;
				comp->sub_section = 0;
				comp->sub_total = 1;
			}
		}
	}

	for (ComponentCategory *cat = db->catalog; cat != NULL; cat = cat->next) {
		for (Component *comp = cat->components; comp != NULL; comp = comp->next) {
			if (storage_is_valid_coord(comp->grid_col, comp->grid_row, comp->grid_layer)) {
				continue;
			}
			int col = 0, row = 0, layer = 0, sub = 0, sub_total = 1;
			if (storage_find_next_free_slot(db, cat->category_name,
			                                &col, &row, &layer, &sub, &sub_total)) {
				comp->grid_col = col;
				comp->grid_row = row;
				comp->grid_layer = layer;
				comp->sub_section = sub;
				comp->sub_total = sub_total;
				db->grid[layer - 1][row - 1][col - 1].slots[sub - 1] = comp;
			}
		}
	}
}

int storage_move_component(StorageDB *db, Component *comp,
                           int col, int row, int layer, int sub,
                           int replace_existing)
{
	if (comp == NULL || !storage_is_valid_coord(col, row, layer)) {
		return 0;
	}
	StorageCell *cell = &db->grid[layer - 1][row - 1][col - 1];
	if (sub < 1 || sub > cell->sub_count) {
		sub = 1;
	}
	Component *occupant = cell->slots[sub - 1];
	if (occupant != NULL && occupant != comp) {
		if (!replace_existing) {
			return 0;
		}
		occupant->grid_col = 0;
		occupant->grid_row = 0;
		occupant->grid_layer = 0;
		occupant->sub_section = 0;
		occupant->sub_total = 1;
	}

	comp->grid_col = col;
	comp->grid_row = row;
	comp->grid_layer = layer;
	comp->sub_section = sub;
	comp->sub_total = cell->sub_count;
	storage_rebuild_grid(db);
	return 1;
}

int storage_save(const StorageDB *db)
{
	FILE *f = fopen(db->db_path, "w");
	if (f == NULL) {
		return 0;
	}
	for (const ComponentCategory *cc = db->catalog; cc != NULL; cc = cc->next) {
		for (const Component *cm = cc->components; cm != NULL; cm = cm->next) {
			fprintf(f, "%s,%s,%d,%s,%d,%d,%d,%d,%d\n",
			        cc->category_name, cm->name, cm->quantity, cm->unit,
			        cm->grid_col, cm->grid_row, cm->grid_layer,
			        cm->sub_section, cm->sub_total);
		}
	}
	fclose(f);
	return 1;
}

int storage_load(StorageDB *db)
{
	FILE *f = fopen(db->db_path, "r");
	if (f == NULL) {
		if (errno == ENOENT) {
			FILE *create = fopen(db->db_path, "w");
			if (create != NULL) {
				fclose(create);
			}
			storage_rebuild_grid(db);
			return 1;
		}
		return 0;
	}

	char buffer[STORAGE_LINE_BUF_SIZE];
	while (fgets(buffer, sizeof(buffer), f) != NULL) {
		buffer[strcspn(buffer, "\r\n")] = '\0';
		if (buffer[0] == '\0') {
			continue;
		}

		char *ct_name = buffer;
		char *ptr = strchr(ct_name, ',');
		if (ptr == NULL) continue;
		*ptr = '\0';

		char *cm_name = ptr + 1;
		ptr = strchr(cm_name, ',');
		if (ptr == NULL) continue;
		*ptr = '\0';

		char *qty_str = ptr + 1;
		ptr = strchr(qty_str, ',');
		if (ptr == NULL) continue;
		*ptr = '\0';

		char *unit = ptr + 1;
		int col = 0, row = 0, layer = 0, sub = 0, sub_total = 1;
		char *extra = strchr(unit, ',');
		if (extra != NULL) {
			*extra = '\0';
			char *f1 = extra + 1;
			char *p2 = strchr(f1, ',');
			if (p2 != NULL) {
				*p2 = '\0';
				char *f2 = p2 + 1;
				char *p3 = strchr(f2, ',');
				if (p3 != NULL) {
					*p3 = '\0';
					char *f3 = p3 + 1;
					char *p4 = strchr(f3, ',');
					if (p4 != NULL) {
						*p4 = '\0';
						char *f4 = p4 + 1;
						char *p5 = strchr(f4, ',');
						if (p5 != NULL) {
							*p5 = '\0';
							parse_int_field(p5 + 1, &sub_total);
							if (!parse_int_field(f1, &col) ||
							    !parse_int_field(f2, &row) ||
							    !parse_int_field(f3, &layer) ||
							    !parse_int_field(f4, &sub) ||
							    !storage_is_valid_coord(col, row, layer)) {
								col = row = layer = sub = 0;
							}
						} else {
							parse_int_field(f4, &sub_total);
							if (parse_int_field(f1, &col) &&
							    parse_int_field(f2, &row) &&
							    parse_int_field(f3, &sub) &&
							    storage_is_valid_coord(col, row, 1)) {
								layer = 1;
							} else {
								col = row = layer = sub = 0;
							}
						}
					}
				}
			}
		}

		int parsed_qty = 0;
		if (!parse_int_field(qty_str, &parsed_qty)) {
			continue;
		}

		ComponentCategory *cat = storage_get_category(db, ct_name);
		if (cat == NULL) {
			cat = storage_add_category(db, ct_name);
		}
		Component *comp = storage_add_component(cat, cm_name, parsed_qty, unit);
		comp->grid_col = col;
		comp->grid_row = row;
		comp->grid_layer = layer;
		comp->sub_section = sub;
		comp->sub_total = storage_is_valid_coord(col, row, layer)
		                      ? storage_cell_max_subsections(col)
		                      : 1;
	}

	fclose(f);
	storage_rebuild_grid(db);
	return 1;
}
