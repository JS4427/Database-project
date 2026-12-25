#include "storage_static.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int pico_str_contains_ci(const char *haystack, const char *needle)
{
	if (!haystack || !needle || !needle[0]) return 0;
	size_t nlen = strlen(needle);
	for (size_t i = 0; haystack[i]; i++) {
		size_t j = 0;
		while (j < nlen && haystack[i + j] &&
		       tolower((unsigned char)haystack[i + j]) ==
		           tolower((unsigned char)needle[j])) {
			j++;
		}
		if (j == nlen) return 1;
	}
	return 0;
}

const char *pico_layer_label(int layer)
{
	switch (layer) {
	case 1: return "Bot";
	case 2: return "Mid";
	case 3: return "Top";
	default: return "?";
	}
}

static void init_grid_cells(PicoStorage *st)
{
	for (int l = 0; l < PICO_GRID_LAYERS; l++) {
		for (int r = 0; r < PICO_GRID_ROWS; r++) {
			for (int c = 0; c < PICO_GRID_COLS; c++) {
				st->grid[l][r][c].sub_count = (c == 0) ? PICO_MAX_SUBS : 1;
				for (int s = 0; s < PICO_MAX_SUBS; s++) {
					st->grid[l][r][c].slot_item[s] = -1;
				}
			}
		}
	}
}

void pico_storage_init(PicoStorage *st)
{
	memset(st, 0, sizeof(*st));
	init_grid_cells(st);
}

void pico_storage_rebuild_grid(PicoStorage *st)
{
	init_grid_cells(st);
	for (int i = 0; i < st->item_count; i++) {
		PicoItem *it = &st->items[i];
		if (!it->used) continue;
		if (it->col < 1 || it->col > PICO_GRID_COLS ||
		    it->row < 1 || it->row > PICO_GRID_ROWS ||
		    it->layer < 1 || it->layer > PICO_GRID_LAYERS) {
			continue;
		}
		PicoCell *cell = &st->grid[it->layer - 1][it->row - 1][it->col - 1];
		uint8_t sub = (it->sub >= 1 && it->sub <= cell->sub_count) ? it->sub : 1;
		it->sub = sub;
		it->sub_total = cell->sub_count;
		if (cell->slot_item[sub - 1] < 0) {
			cell->slot_item[sub - 1] = (int8_t)i;
		}
	}
}

static void copy_field(char *dst, size_t dst_size, const char *src, size_t len)
{
	if (len >= dst_size) len = dst_size - 1;
	memcpy(dst, src, len);
	dst[len] = '\0';
}

int pico_storage_parse_csv(PicoStorage *st, const char *csv_text)
{
	pico_storage_init(st);
	if (!csv_text) return 0;

	const char *p = csv_text;
	while (*p && st->item_count < PICO_MAX_ITEMS) {
		const char *line_end = strchr(p, '\n');
		size_t line_len = line_end ? (size_t)(line_end - p) : strlen(p);
		while (line_len > 0 && (p[line_len - 1] == '\r' || p[line_len - 1] == '\n')) {
			line_len--;
		}

		if (line_len > 0) {
			char line[160];
			copy_field(line, sizeof(line), p, line_len);

			char *fields[9] = { 0 };
			int nf = 0;
			char *tok = line;
			while (nf < 9) {
				fields[nf++] = tok;
				char *comma = strchr(tok, ',');
				if (!comma) break;
				*comma = '\0';
				tok = comma + 1;
			}

			if (nf >= 4) {
				PicoItem *it = &st->items[st->item_count];
				memset(it, 0, sizeof(*it));
				it->used = 1;
				snprintf(it->category, sizeof(it->category), "%s", fields[0]);
				snprintf(it->name, sizeof(it->name), "%s", fields[1]);
				it->quantity = (int32_t)strtol(fields[2], NULL, 10);
				snprintf(it->unit, sizeof(it->unit), "%s", fields[3]);
				if (nf >= 9) {
					it->col = (uint8_t)atoi(fields[4]);
					it->row = (uint8_t)atoi(fields[5]);
					it->layer = (uint8_t)atoi(fields[6]);
					it->sub = (uint8_t)atoi(fields[7]);
					it->sub_total = (uint8_t)atoi(fields[8]);
				} else if (nf == 8) {
					it->col = (uint8_t)atoi(fields[4]);
					it->row = (uint8_t)atoi(fields[5]);
					it->layer = 1;
					it->sub = (uint8_t)atoi(fields[6]);
					it->sub_total = (uint8_t)atoi(fields[7]);
				}
				st->item_count++;
			}
		}

		if (!line_end) break;
		p = line_end + 1;
	}

	pico_storage_rebuild_grid(st);
	return st->item_count;
}

size_t pico_storage_format_csv(const PicoStorage *st, char *out_buf, size_t out_size)
{
	size_t off = 0;
	if (!out_buf || out_size == 0) return 0;
	out_buf[0] = '\0';

	for (int i = 0; i < st->item_count; i++) {
		const PicoItem *it = &st->items[i];
		if (!it->used) continue;
		int n = snprintf(out_buf + off, out_size - off,
		                 "%s,%s,%ld,%s,%u,%u,%u,%u,%u\n",
		                 it->category, it->name, (long)it->quantity, it->unit,
		                 it->col, it->row, it->layer, it->sub, it->sub_total);
		if (n < 0 || (size_t)n >= out_size - off) break;
		off += (size_t)n;
	}
	return off;
}

void pico_storage_load_demo(PicoStorage *st)
{
	static const char *DEMO_CSV =
		"Resistors,10K Resistor,150,Ohms,1,1,1,1,3\n"
		"Resistors,1K Resistor,100,Ohms,1,1,1,2,3\n"
		"Resistors,100 Resistor,75,Ohms,1,2,1,1,3\n"
		"Inductors,100uH Inductor,100,Henries,2,1,1,1,1\n"
		"Inductors,10uH Inductor,10,Henries,3,1,1,1,1\n"
		"Switches,Switch,20,In Stock,2,2,1,1,1\n";
	pico_storage_parse_csv(st, DEMO_CSV);
}

void pico_storage_count_usage(const PicoStorage *st, int *bins_used,
                              int *slots_used, int *slots_total)
{
	int bu = 0, su = 0, stot = 0;
	for (int l = 0; l < PICO_GRID_LAYERS; l++) {
		for (int r = 0; r < PICO_GRID_ROWS; r++) {
			for (int c = 0; c < PICO_GRID_COLS; c++) {
				const PicoCell *cell = &st->grid[l][r][c];
				int used = 0;
				stot += cell->sub_count;
				for (int s = 0; s < cell->sub_count; s++) {
					if (cell->slot_item[s] >= 0) used++;
				}
				su += used;
				if (used > 0) bu++;
			}
		}
	}
	if (bins_used) *bins_used = bu;
	if (slots_used) *slots_used = su;
	if (slots_total) *slots_total = stot;
}
