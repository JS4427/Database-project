#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

#define DB_FILE "database.db"
#define LINE_BUF_SIZE 256
#define GRID_COLS 3
#define GRID_ROWS 3
#define GRID_LAYERS 3
#define MAX_SUBSECTIONS 3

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
	const char *default_category;
	Component *slots[MAX_SUBSECTIONS];
} StorageCell;

static ComponentCategory *catalog = NULL;

/*
 * 3x3x3 storage matrix indexed as storage_grid[layer - 1][row - 1][col - 1]
 * matching 1-based coordinates (col, row, layer). Only col == 1 bins along
 * the three vertical layers have 3 sub-sections; columns 2..3 are single bins.
 */
static StorageCell storage_grid[GRID_LAYERS][GRID_ROWS][GRID_COLS];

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

static ComponentCategory *get_category(const char *name)
{
	for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
		if (strcmp(name, cat->category_name) == 0) {
			return cat;
		}
	}
	return NULL;
}

static ComponentCategory *get_category_by_index(int index)
{
	int i = 0;
	for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
		if (i == index) {
			return cat;
		}
		i++;
	}
	return NULL;
}

static Component *get_component_by_index(ComponentCategory *cat, int index)
{
	int i = 0;
	for (Component *comp = cat->components; comp != NULL; comp = comp->next) {
		if (i == index) {
			return comp;
		}
		i++;
	}
	return NULL;
}

static ComponentCategory *add_category(const char *name)
{
	ComponentCategory *new_cat = malloc(sizeof(ComponentCategory));
	if (new_cat == NULL) {
		fprintf(stderr, "Out of memory!\n");
		exit(10);
	}

	new_cat->category_name = copy_string(name);
	new_cat->components = NULL;
	new_cat->next = NULL;

	if (catalog == NULL) {
		catalog = new_cat;
	} else {
		ComponentCategory *tail = catalog;
		while (tail->next != NULL) {
			tail = tail->next;
		}
		tail->next = new_cat;
	}

	return new_cat;
}

static Component *add_component(ComponentCategory *cat, const char *name, int quantity, const char *unit)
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

static int str_contains_ci(const char *haystack, const char *needle)
{
	if (haystack == NULL || needle == NULL || needle[0] == '\0') {
		return 0;
	}

	size_t nlen = strlen(needle);
	for (size_t i = 0; haystack[i] != '\0'; i++) {
		size_t j = 0;
		while (j < nlen && haystack[i + j] != '\0' &&
		       tolower((unsigned char)haystack[i + j]) == tolower((unsigned char)needle[j])) {
			j++;
		}
		if (j == nlen) {
			return 1;
		}
	}
	return 0;
}

static int cell_max_subsections(int col)
{
	return (col == 1) ? MAX_SUBSECTIONS : 1;
}

static int is_valid_grid_coord(int col, int row, int layer)
{
	return col >= 1 && col <= GRID_COLS &&
	       row >= 1 && row <= GRID_ROWS &&
	       layer >= 1 && layer <= GRID_LAYERS;
}

static const ComponentCategory *find_category_of_component(const Component *target)
{
	if (target == NULL) {
		return NULL;
	}
	for (const ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
		for (const Component *comp = cat->components; comp != NULL; comp = comp->next) {
			if (comp == target) {
				return cat;
			}
		}
	}
	return NULL;
}

static void init_storage_grid_defaults(void)
{
	for (int l = 0; l < GRID_LAYERS; l++) {
		for (int r = 0; r < GRID_ROWS; r++) {
			for (int c = 0; c < GRID_COLS; c++) {
				storage_grid[l][r][c].sub_count = cell_max_subsections(c + 1);
				storage_grid[l][r][c].default_category = NULL;
				for (int s = 0; s < MAX_SUBSECTIONS; s++) {
					storage_grid[l][r][c].slots[s] = NULL;
				}
			}
		}
	}
}

static int find_next_free_slot(const char *cat_name,
                               int *out_col,
                               int *out_row,
                               int *out_layer,
                               int *out_sub,
                               int *out_sub_total)
{
	int prefer_multi = str_contains_ci(cat_name, "resistor");

	/* Pass 1: if resistor, prefer the col-1 multi-section bins across the 3 layers */
	if (prefer_multi) {
		for (int l = 0; l < GRID_LAYERS; l++) {
			for (int r = 0; r < GRID_ROWS; r++) {
				StorageCell *cell = &storage_grid[l][r][0];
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

	/* Pass 2: normal single bins (cols 2..3) first, then col-1 multi-section bins */
	for (int pass = 0; pass < 2; pass++) {
		for (int l = 0; l < GRID_LAYERS; l++) {
			for (int r = 0; r < GRID_ROWS; r++) {
				for (int c = 0; c < GRID_COLS; c++) {
					StorageCell *cell = &storage_grid[l][r][c];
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

static void rebuild_storage_grid(void)
{
	init_storage_grid_defaults();

	/* Pass 1: place components that already have valid 3x3x3 coordinates */
	for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
		for (Component *comp = cat->components; comp != NULL; comp = comp->next) {
			if (!is_valid_grid_coord(comp->grid_col, comp->grid_row, comp->grid_layer)) {
				continue;
			}

			int l = comp->grid_layer - 1;
			int r = comp->grid_row - 1;
			int c = comp->grid_col - 1;
			int max_subs = storage_grid[l][r][c].sub_count;

			int sub = comp->sub_section;
			if (sub < 1 || sub > max_subs) {
				sub = 1;
			}

			if (storage_grid[l][r][c].slots[sub - 1] == NULL) {
				storage_grid[l][r][c].slots[sub - 1] = comp;
				comp->sub_section = sub;
				comp->sub_total = max_subs;
			} else {
				/* Duplicate or invalid slot in file: defer to Pass 2 auto-placement */
				comp->grid_col = 0;
				comp->grid_row = 0;
				comp->grid_layer = 0;
				comp->sub_section = 0;
				comp->sub_total = 1;
			}
		}
	}

	/* Pass 2: assign legacy/unplaced components to available 3x3x3 slots */
	for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
		for (Component *comp = cat->components; comp != NULL; comp = comp->next) {
			if (is_valid_grid_coord(comp->grid_col, comp->grid_row, comp->grid_layer)) {
				continue;
			}
			int col = 0, row = 0, layer = 0, sub = 0, sub_total = 1;
			if (find_next_free_slot(cat->category_name, &col, &row, &layer, &sub, &sub_total)) {
				comp->grid_col = col;
				comp->grid_row = row;
				comp->grid_layer = layer;
				comp->sub_section = sub;
				comp->sub_total = sub_total;
				storage_grid[layer - 1][row - 1][col - 1].slots[sub - 1] = comp;
			}
		}
	}
}

static void free_catalog(void)
{
	init_storage_grid_defaults();
	ComponentCategory *cat = catalog;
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
	catalog = NULL;
}

static int parse_int_field(const char *s, int *out)
{
	if (s == NULL || s[0] == '\0') {
		return 0;
	}
	char *endptr = NULL;
	errno = 0;
	long val = strtol(s, &endptr, 10);
	if (errno != 0 || endptr == s || *endptr != '\0' || val < INT_MIN || val > INT_MAX) {
		return 0;
	}
	*out = (int)val;
	return 1;
}

static void save_database(void)
{
	FILE *f = fopen(DB_FILE, "w");
	if (f == NULL) {
		printf("Failed to open database for writing!\n");
		exit(1);
	}

	for (ComponentCategory *cc = catalog; cc != NULL; cc = cc->next) {
		for (Component *cm = cc->components; cm != NULL; cm = cm->next) {
			fprintf(f, "%s,%s,%d,%s,%d,%d,%d,%d,%d\n",
			        cc->category_name, cm->name, cm->quantity, cm->unit,
			        cm->grid_col, cm->grid_row, cm->grid_layer,
			        cm->sub_section, cm->sub_total);
		}
	}

	fclose(f);
}

static void read_database(void)
{
	FILE *f = fopen(DB_FILE, "r");
	if (f == NULL) {
		if (errno == ENOENT) {
			FILE *create = fopen(DB_FILE, "w");
			if (create == NULL) {
				perror("Failed to create database");
				exit(1);
			}
			fclose(create);
			rebuild_storage_grid();
			return;
		}
		perror("Failed to open database for reading");
		exit(1);
	}

	char buffer[LINE_BUF_SIZE];
	while (fgets(buffer, sizeof(buffer), f) != NULL) {
		buffer[strcspn(buffer, "\r\n")] = '\0';
		if (buffer[0] == '\0') {
			continue;
		}

		char *ct_name = buffer;
		char *ptr = strchr(ct_name, ',');
		if (ptr == NULL) {
			continue;
		}
		*ptr = '\0';

		char *cm_name = ptr + 1;
		ptr = strchr(cm_name, ',');
		if (ptr == NULL) {
			continue;
		}
		*ptr = '\0';

		char *qty_str = ptr + 1;
		ptr = strchr(qty_str, ',');
		if (ptr == NULL) {
			continue;
		}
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
							/* 9-field format: col,row,layer,sub,sub_total */
							*p5 = '\0';
							parse_int_field(p5 + 1, &sub_total);
							if (!parse_int_field(f1, &col) ||
							    !parse_int_field(f2, &row) ||
							    !parse_int_field(f3, &layer) ||
							    !parse_int_field(f4, &sub) ||
							    !is_valid_grid_coord(col, row, layer)) {
								col = row = layer = sub = 0;
							}
						} else {
							/* Legacy 8-field format: col,row,sub,sub_total */
							parse_int_field(f4, &sub_total);
							if (parse_int_field(f1, &col) &&
							    parse_int_field(f2, &row) &&
							    parse_int_field(f3, &sub) &&
							    is_valid_grid_coord(col, row, 1)) {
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

		ComponentCategory *cat = get_category(ct_name);
		if (cat == NULL) {
			cat = add_category(ct_name);
		}

		Component *comp = add_component(cat, cm_name, parsed_qty, unit);
		comp->grid_col = col;
		comp->grid_row = row;
		comp->grid_layer = layer;
		comp->sub_section = sub;
		comp->sub_total = is_valid_grid_coord(col, row, layer)
		                      ? cell_max_subsections(col)
		                      : 1;
	}

	fclose(f);
	rebuild_storage_grid();
}

typedef enum {
	KEY_NONE = 0,
	KEY_UP,
	KEY_DOWN,
	KEY_LEFT,
	KEY_RIGHT,
	KEY_SELECT,
	KEY_BACK,
	KEY_TAB,
	KEY_1,
	KEY_2,
	KEY_3,
	KEY_LAYER_UP,
	KEY_LAYER_DOWN,
	KEY_SPIN_TOGGLE,
	KEY_SPIN_LEFT,
	KEY_SPIN_RIGHT,
	KEY_SPIN_RESET,
	KEY_EOF
} InputKey;

typedef enum {
	MENU_ACT_NONE = 0,
	MENU_ACT_UP,
	MENU_ACT_DOWN,
	MENU_ACT_SELECT,
	MENU_ACT_BACK,
	MENU_ACT_SPIN_TOGGLE,
	MENU_ACT_SPIN_LEFT,
	MENU_ACT_SPIN_RIGHT,
	MENU_ACT_SPIN_RESET,
	MENU_ACT_EOF
} MenuAction;

static struct termios orig_termios;
static int is_stdin_tty = 0;
static int is_stdout_tty = 0;
static int raw_mode_active = 0;

static void terminal_restore(void)
{
	if (is_stdout_tty && raw_mode_active) {
		printf("\x1b[?25h");
		fflush(stdout);
	}
	if (is_stdin_tty && raw_mode_active) {
		tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
		raw_mode_active = 0;
	}
}

static void terminal_signal_handler(int sig)
{
	if (is_stdout_tty && raw_mode_active) {
		ssize_t unused = write(STDOUT_FILENO, "\x1b[?25h", 6);
		(void)unused;
	}
	if (is_stdin_tty && raw_mode_active) {
		tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
	}
	_exit(128 + sig);
}

static void terminal_init(void)
{
	is_stdin_tty = isatty(STDIN_FILENO);
	is_stdout_tty = isatty(STDOUT_FILENO);
	if (!is_stdin_tty) {
		return;
	}

	if (tcgetattr(STDIN_FILENO, &orig_termios) == -1) {
		is_stdin_tty = 0;
		return;
	}

	atexit(terminal_restore);

	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = terminal_signal_handler;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
}

static void terminal_set_raw_mode(void)
{
	if (!is_stdin_tty || raw_mode_active) {
		return;
	}

	struct termios raw = orig_termios;
	raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
	raw.c_cc[VMIN] = 1;
	raw.c_cc[VTIME] = 0;

	if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
		raw_mode_active = 1;
		if (is_stdout_tty) {
			printf("\x1b[?25l");
			fflush(stdout);
		}
	}
}

static void terminal_set_canonical_mode(void)
{
	if (!is_stdin_tty || !raw_mode_active) {
		return;
	}

	if (is_stdout_tty) {
		printf("\x1b[?25h");
		fflush(stdout);
	}
	if (tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios) == 0) {
		raw_mode_active = 0;
	}
}

static char *format_string(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	int needed = vsnprintf(NULL, 0, fmt, args);
	va_end(args);

	if (needed < 0) {
		fprintf(stderr, "Formatting error!\n");
		exit(10);
	}

	char *buf = malloc((size_t)needed + 1);
	if (buf == NULL) {
		fprintf(stderr, "Out of memory!\n");
		exit(10);
	}

	va_start(args, fmt);
	vsnprintf(buf, (size_t)needed + 1, fmt, args);
	va_end(args);
	return buf;
}

static void free_string_array(char **arr, int count)
{
	for (int i = 0; i < count; i++) {
		free(arr[i]);
	}
	free(arr);
}

static int read_byte_blocking(unsigned char *out)
{
	while (1) {
		ssize_t n = read(STDIN_FILENO, out, 1);
		if (n == 1) {
			return 1;
		}
		if (n == 0) {
			return 0;
		}
		if (errno == EINTR) {
			continue;
		}
		return 0;
	}
}

static int has_pending_input(int timeout_ms)
{
	fd_set rfds;
	FD_ZERO(&rfds);
	FD_SET(STDIN_FILENO, &rfds);

	struct timeval tv;
	tv.tv_sec = timeout_ms / 1000;
	tv.tv_usec = (timeout_ms % 1000) * 1000;

	int rc = select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv);
	return rc > 0 && FD_ISSET(STDIN_FILENO, &rfds);
}

/*
 * Reads a single button/key press in non-canonical mode (rising-edge trigger:
 * acts immediately on press without waiting for Enter).
 */
static int wait_for_input_key(int timeout_ms, InputKey *out_key)
{
	terminal_set_raw_mode();

	if (timeout_ms >= 0 && !has_pending_input(timeout_ms)) {
		if (out_key != NULL) {
			*out_key = KEY_NONE;
		}
		return 0;
	}

	unsigned char c = 0;
	if (!read_byte_blocking(&c)) {
		*out_key = KEY_EOF;
		return 1;
	}

	if (c == '\x1b') {
		if (!has_pending_input(30)) {
			*out_key = KEY_BACK;
			return 1;
		}

		unsigned char c2 = 0;
		if (!read_byte_blocking(&c2)) {
			*out_key = KEY_EOF;
			return 1;
		}

		if (c2 == '[' || c2 == 'O') {
			if (!has_pending_input(30)) {
				*out_key = KEY_NONE;
				return 1;
			}

			unsigned char c3 = 0;
			if (!read_byte_blocking(&c3)) {
				*out_key = KEY_EOF;
				return 1;
			}

			unsigned char first_num = 0;
			if (c3 >= '0' && c3 <= '9') {
				first_num = c3;
				/* Drain extended CSI sequence (e.g. \x1b[1;5A or \x1b[5~) */
				while (has_pending_input(10)) {
					unsigned char ext = 0;
					if (!read_byte_blocking(&ext)) {
						*out_key = KEY_EOF;
						return 1;
					}
					if ((ext >= 'A' && ext <= 'Z') ||
					    (ext >= 'a' && ext <= 'z') || ext == '~') {
						c3 = ext;
						break;
					}
				}
			}

			switch (c3) {
			case 'A':
				*out_key = KEY_UP;
				return 1;
			case 'B':
				*out_key = KEY_DOWN;
				return 1;
			case 'C':
				*out_key = KEY_RIGHT;
				return 1;
			case 'D':
				*out_key = KEY_LEFT;
				return 1;
			case '~':
				if (first_num == '5') {
					*out_key = KEY_LAYER_UP;
					return 1;
				}
				if (first_num == '6') {
					*out_key = KEY_LAYER_DOWN;
					return 1;
				}
				*out_key = KEY_NONE;
				return 1;
			default:
				*out_key = KEY_NONE;
				return 1;
			}
		}

		*out_key = KEY_NONE;
		return 1;
	}

	switch (c) {
	case 'w':
	case 'W':
	case 'k':
	case 'K':
		*out_key = KEY_UP;
		break;
	case 's':
	case 'S':
	case 'j':
	case 'J':
		*out_key = KEY_DOWN;
		break;
	case 'd':
	case 'D':
		*out_key = KEY_RIGHT;
		break;
	case 'a':
	case 'A':
		*out_key = KEY_LEFT;
		break;
	case ' ':
	case '\n':
	case '\r':
		*out_key = KEY_SELECT;
		break;
	case 'q':
	case 'Q':
	case '\b':
	case 127:
		*out_key = KEY_BACK;
		break;
	case '\t':
		*out_key = KEY_TAB;
		break;
	case '1':
		*out_key = KEY_1;
		break;
	case '2':
		*out_key = KEY_2;
		break;
	case '3':
		*out_key = KEY_3;
		break;
	case 'e':
	case 'E':
	case '+':
	case '=':
		*out_key = KEY_LAYER_UP;
		break;
	case 'c':
	case 'C':
	case '-':
	case '_':
		*out_key = KEY_LAYER_DOWN;
		break;
	case 'p':
	case 'P':
		*out_key = KEY_SPIN_TOGGLE;
		break;
	case '[':
	case ',':
	case '<':
		*out_key = KEY_SPIN_LEFT;
		break;
	case ']':
	case '.':
	case '>':
		*out_key = KEY_SPIN_RIGHT;
		break;
	case '0':
		*out_key = KEY_SPIN_RESET;
		break;
	default:
		*out_key = KEY_NONE;
		break;
	}
	return 1;
}

static MenuAction key_to_menu_action(InputKey key)
{
	switch (key) {
	case KEY_UP:
		return MENU_ACT_UP;
	case KEY_DOWN:
		return MENU_ACT_DOWN;
	case KEY_RIGHT:
	case KEY_SELECT:
		return MENU_ACT_SELECT;
	case KEY_LEFT:
	case KEY_BACK:
		return MENU_ACT_BACK;
	case KEY_SPIN_TOGGLE:
		return MENU_ACT_SPIN_TOGGLE;
	case KEY_SPIN_LEFT:
		return MENU_ACT_SPIN_LEFT;
	case KEY_SPIN_RIGHT:
		return MENU_ACT_SPIN_RIGHT;
	case KEY_SPIN_RESET:
		return MENU_ACT_SPIN_RESET;
	case KEY_EOF:
		return MENU_ACT_EOF;
	case KEY_NONE:
	default:
		return MENU_ACT_NONE;
	}
}

static int wait_for_menu_action(int timeout_ms, MenuAction *out_act)
{
	InputKey key = KEY_NONE;
	if (!wait_for_input_key(timeout_ms, &key)) {
		if (out_act != NULL) {
			*out_act = MENU_ACT_NONE;
		}
		return 0;
	}
	*out_act = key_to_menu_action(key);
	return 1;
}

static int read_line(const char *prompt, char *buf, size_t size)
{
	terminal_set_canonical_mode();

	printf("%s", prompt);
	fflush(stdout);

	size_t idx = 0;
	int got_any = 0;
	unsigned char ch = 0;

	while (1) {
		int ok = read_byte_blocking(&ch);
		if (!ok) {
			if (!got_any) {
				return 0;
			}
			break;
		}
		got_any = 1;
		if (ch == '\n') {
			break;
		}
		if (idx + 1 < size) {
			buf[idx++] = (char)ch;
		}
	}

	buf[idx] = '\0';
	if (idx > 0 && buf[idx - 1] == '\r') {
		buf[idx - 1] = '\0';
	}

	return 1;
}

static int read_nonempty_csv_field(const char *prompt, char *buf, size_t size)
{
	while (1) {
		if (!read_line(prompt, buf, size)) {
			return 0;
		}
		if (buf[0] == '\0') {
			printf("Input cannot be empty. Please try again.\n");
			continue;
		}
		if (strchr(buf, ',') != NULL) {
			printf("Input cannot contain commas (','). Please try again.\n");
			continue;
		}
		return 1;
	}
}

static int read_int(const char *prompt, int *out, int *eof)
{
	char buf[LINE_BUF_SIZE];
	if (!read_line(prompt, buf, sizeof(buf))) {
		*eof = 1;
		return 0;
	}
	*eof = 0;

	if (buf[0] == '\0') {
		return 0;
	}

	char *endptr = NULL;
	errno = 0;
	long val = strtol(buf, &endptr, 10);
	if (errno != 0 || endptr == buf || *endptr != '\0' || val < INT_MIN || val > INT_MAX) {
		return 0;
	}

	*out = (int)val;
	return 1;
}

static int read_int_in_range_default(const char *prompt,
                                     int default_val,
                                     int min_val,
                                     int max_val,
                                     int *out,
                                     int *eof)
{
	while (1) {
		char buf[LINE_BUF_SIZE];
		if (!read_line(prompt, buf, sizeof(buf))) {
			*eof = 1;
			return 0;
		}
		*eof = 0;

		if (buf[0] == '\0') {
			*out = default_val;
			return 1;
		}

		int val = 0;
		if (parse_int_field(buf, &val) && val >= min_val && val <= max_val) {
			*out = val;
			return 1;
		}

		printf("Please enter an integer from %d to %d (or press Enter for %d).\n",
		       min_val, max_val, default_val);
	}
}

#define VIEW_W 40
#define VIEW_H 14
#define VIEW_PI 3.14159265358979323846
#define VIEW_DEFAULT_YAW 0.62
#define VIEW_PITCH 0.42
#define VIEW_YAW_STEP 0.18
#define VIEW_AUTO_SPIN_STEP 0.08
#define VIEW_SPIN_INTERVAL_MS 90

enum {
	STYLE_EMPTY = 0,
	STYLE_EDGE = 1,
	STYLE_EMPTY_NODE = 2,
	STYLE_MULTI_EMPTY = 3,
	STYLE_OCCUPIED = 4,
	STYLE_TARGET = 5,
	STYLE_AXIS = 6
};

static double view_yaw = VIEW_DEFAULT_YAW;
static int spin_enabled = 1;

static void normalize_view_yaw(void)
{
	while (view_yaw >= 2.0 * VIEW_PI) {
		view_yaw -= 2.0 * VIEW_PI;
	}
	while (view_yaw < 0.0) {
		view_yaw += 2.0 * VIEW_PI;
	}
}

static void handle_view_spin_key(InputKey key)
{
	switch (key) {
	case KEY_SPIN_TOGGLE:
		spin_enabled = !spin_enabled;
		break;
	case KEY_SPIN_LEFT:
		spin_enabled = 0;
		view_yaw -= VIEW_YAW_STEP;
		normalize_view_yaw();
		break;
	case KEY_SPIN_RIGHT:
		spin_enabled = 0;
		view_yaw += VIEW_YAW_STEP;
		normalize_view_yaw();
		break;
	case KEY_SPIN_RESET:
		view_yaw = VIEW_DEFAULT_YAW;
		break;
	default:
		break;
	}
}

static const char *layer_label(int layer)
{
	switch (layer) {
	case 1:
		return "Bot";
	case 2:
		return "Mid";
	case 3:
		return "Top";
	default:
		return "?";
	}
}

static void project_3d_point(double x, double y, double z,
                             double cyaw, double syaw,
                             double cpitch, double spitch,
                             int *out_sx, int *out_sy, double *out_depth)
{
	double rx = x * cyaw + z * syaw;
	double rz = -x * syaw + z * cyaw;
	double ry = y * cpitch - rz * spitch;
	double depth = y * spitch + rz * cpitch;

	double persp = 3.1 / (4.1 + depth);
	double sx = (VIEW_W - 1) * 0.5 + rx * persp * 11.4;
	double sy = (VIEW_H - 1) * 0.5 - ry * persp * 5.2;

	*out_sx = (int)llround(sx);
	*out_sy = (int)llround(sy);
	*out_depth = depth;
}

static void canvas_put(char chars[VIEW_H][VIEW_W],
                       unsigned char styles[VIEW_H][VIEW_W],
                       double zbuf[VIEW_H][VIEW_W],
                       int x, int y, double depth, char ch, unsigned char style)
{
	if (x < 0 || x >= VIEW_W || y < 0 || y >= VIEW_H) {
		return;
	}
	/* Higher priority styles always win ties or close depths for crisp nodes */
	int existing_style = styles[y][x];
	if (existing_style == STYLE_TARGET && style != STYLE_TARGET) {
		return;
	}
	if (style == STYLE_TARGET || existing_style == STYLE_EMPTY ||
	    (style > existing_style && style >= STYLE_EMPTY_NODE && existing_style == STYLE_EDGE) ||
	    (style >= existing_style && depth < zbuf[y][x] + 1e-6) ||
	    (depth < zbuf[y][x] - 0.15 && style >= existing_style)) {
		chars[y][x] = ch;
		styles[y][x] = style;
		zbuf[y][x] = depth;
	}
}

static void canvas_draw_line(char chars[VIEW_H][VIEW_W],
                             unsigned char styles[VIEW_H][VIEW_W],
                             double zbuf[VIEW_H][VIEW_W],
                             int x0, int y0, double z0,
                             int x1, int y1, double z1,
                             unsigned char style)
{
	int dx = abs(x1 - x0);
	int dy = abs(y1 - y0);
	int sx = (x0 < x1) ? 1 : -1;
	int sy = (y0 < y1) ? 1 : -1;
	int err = dx - dy;
	int steps = (dx > dy) ? dx : dy;

	char ch = '.';
	if (steps > 0) {
		if (dy == 0 || dx > dy * 2) {
			ch = '-';
		} else if (dx == 0 || dy > dx * 2) {
			ch = '|';
		} else {
			ch = ((x1 - x0) * (y1 - y0) > 0) ? '\\' : '/';
		}
	}

	int step = 0;
	while (1) {
		double t = (steps > 0) ? ((double)step / (double)steps) : 0.0;
		double z = z0 + (z1 - z0) * t;
		canvas_put(chars, styles, zbuf, x0, y0, z + 0.05, ch, style);
		if (x0 == x1 && y0 == y1) {
			break;
		}
		int e2 = err * 2;
		if (e2 > -dy) {
			err -= dy;
			x0 += sx;
		}
		if (e2 < dx) {
			err += dx;
			y0 += sy;
		}
		step++;
	}
}

static void render_cube_canvas(char chars[VIEW_H][VIEW_W],
                               unsigned char styles[VIEW_H][VIEW_W],
                               int hl_col, int hl_row, int hl_layer, int hl_sub)
{
	double zbuf[VIEW_H][VIEW_W];
	for (int y = 0; y < VIEW_H; y++) {
		for (int x = 0; x < VIEW_W; x++) {
			chars[y][x] = ' ';
			styles[y][x] = STYLE_EMPTY;
			zbuf[y][x] = 1e9;
		}
	}

	double cyaw = cos(view_yaw);
	double syaw = sin(view_yaw);
	double cpitch = cos(VIEW_PITCH);
	double spitch = sin(VIEW_PITCH);

	static const double corners[8][3] = {
		{ -1.0, -1.0, -1.0 },
		{  1.0, -1.0, -1.0 },
		{  1.0,  1.0, -1.0 },
		{ -1.0,  1.0, -1.0 },
		{ -1.0, -1.0,  1.0 },
		{  1.0, -1.0,  1.0 },
		{  1.0,  1.0,  1.0 },
		{ -1.0,  1.0,  1.0 }
	};
	static const int edges[12][2] = {
		{ 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 },
		{ 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 },
		{ 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
	};

	int c_sx[8], c_sy[8];
	double c_z[8];
	for (int i = 0; i < 8; i++) {
		project_3d_point(corners[i][0], corners[i][1], corners[i][2],
		                 cyaw, syaw, cpitch, spitch,
		                 &c_sx[i], &c_sy[i], &c_z[i]);
	}

	for (int e = 0; e < 12; e++) {
		int a = edges[e][0];
		int b = edges[e][1];
		canvas_draw_line(chars, styles, zbuf,
		                 c_sx[a], c_sy[a], c_z[a],
		                 c_sx[b], c_sy[b], c_z[b], STYLE_EDGE);
	}
	for (int i = 0; i < 8; i++) {
		canvas_put(chars, styles, zbuf, c_sx[i], c_sy[i], c_z[i] + 0.02, '+', STYLE_EDGE);
	}

	/* Plot the 3x3x3 storage bins */
	static const double axis_pos[3] = { -0.66, 0.0, 0.66 };
	for (int l = 0; l < GRID_LAYERS; l++) {
		for (int r = 0; r < GRID_ROWS; r++) {
			for (int c = 0; c < GRID_COLS; c++) {
				int sx = 0, sy = 0;
				double depth = 0.0;
				project_3d_point(axis_pos[c], axis_pos[l], axis_pos[r],
				                 cyaw, syaw, cpitch, spitch,
				                 &sx, &sy, &depth);

				const StorageCell *cell = &storage_grid[l][r][c];
				int used = 0;
				for (int s = 0; s < cell->sub_count; s++) {
					if (cell->slots[s] != NULL) {
						used++;
					}
				}

				int is_target = (c + 1 == hl_col && r + 1 == hl_row && l + 1 == hl_layer);
				if (is_target) {
					char mid = '*';
					if (cell->sub_count > 1 && hl_sub >= 1 && hl_sub <= cell->sub_count) {
						mid = (char)('0' + hl_sub);
					}
					canvas_put(chars, styles, zbuf, sx - 1, sy, depth - 1.0, '[', STYLE_TARGET);
					canvas_put(chars, styles, zbuf, sx, sy, depth - 1.0, mid, STYLE_TARGET);
					canvas_put(chars, styles, zbuf, sx + 1, sy, depth - 1.0, ']', STYLE_TARGET);
				} else if (used > 0) {
					char ch = (cell->sub_count > 1) ? (char)('0' + used) : 'o';
					canvas_put(chars, styles, zbuf, sx, sy, depth, ch, STYLE_OCCUPIED);
				} else if (cell->sub_count > 1) {
					canvas_put(chars, styles, zbuf, sx, sy, depth, ':', STYLE_MULTI_EMPTY);
				} else {
					canvas_put(chars, styles, zbuf, sx, sy, depth, '.', STYLE_EMPTY_NODE);
				}
			}
		}
	}

	/* Compact orientation tag for column 1 (multi-section column) */
	int lbl_x = 0, lbl_y = 0;
	double lbl_z = 0.0;
	project_3d_point(-1.08, 0.0, -0.78, cyaw, syaw, cpitch, spitch, &lbl_x, &lbl_y, &lbl_z);
	canvas_put(chars, styles, zbuf, lbl_x, lbl_y, lbl_z - 0.5, 'c', STYLE_AXIS);
	canvas_put(chars, styles, zbuf, lbl_x + 1, lbl_y, lbl_z - 0.5, '1', STYLE_AXIS);
}

static void print_styled_canvas_row(const char chars[VIEW_H][VIEW_W],
                                    const unsigned char styles[VIEW_H][VIEW_W],
                                    int y)
{
	if (!is_stdout_tty) {
		for (int x = 0; x < VIEW_W; x++) {
			putchar(chars[y][x]);
		}
		return;
	}

	int cur_style = -1;
	for (int x = 0; x < VIEW_W; x++) {
		int st = styles[y][x];
		if (st != cur_style) {
			switch (st) {
			case STYLE_EDGE:
				printf("\x1b[2m");
				break;
			case STYLE_EMPTY_NODE:
				printf("\x1b[2;37m");
				break;
			case STYLE_MULTI_EMPTY:
				printf("\x1b[33m");
				break;
			case STYLE_OCCUPIED:
				printf("\x1b[1;36m");
				break;
			case STYLE_TARGET:
				printf("\x1b[1;30;43m");
				break;
			case STYLE_AXIS:
				printf("\x1b[1;35m");
				break;
			case STYLE_EMPTY:
			default:
				printf("\x1b[0m");
				break;
			}
			cur_style = st;
		}
		putchar(chars[y][x]);
	}
	if (cur_style != STYLE_EMPTY) {
		printf("\x1b[0m");
	}
}

static void print_cabinet_cell(int col, int row, int layer,
                               int hl_col, int hl_row, int hl_layer, int hl_sub)
{
	const StorageCell *cell = &storage_grid[layer - 1][row - 1][col - 1];
	int is_target = (col == hl_col && row == hl_row && layer == hl_layer);

	int used = 0;
	for (int s = 0; s < cell->sub_count; s++) {
		if (cell->slots[s] != NULL) {
			used++;
		}
	}

	int sub_total = cell->sub_count;
	if (sub_total < 1) {
		sub_total = 1;
	} else if (sub_total > MAX_SUBSECTIONS) {
		sub_total = MAX_SUBSECTIONS;
	}
	if (used > sub_total) {
		used = sub_total;
	}

	char text[32];
	if (is_target) {
		if (sub_total > 1 && hl_sub >= 1 && hl_sub <= sub_total) {
			snprintf(text, sizeof(text), "*%d*", hl_sub);
		} else {
			snprintf(text, sizeof(text), ">*<");
		}
	} else if (used > 0) {
		if (sub_total > 1) {
			snprintf(text, sizeof(text), "%d/%d", used, sub_total);
		} else {
			snprintf(text, sizeof(text), " o ");
		}
	} else if (sub_total > 1) {
		snprintf(text, sizeof(text), " : ");
	} else {
		snprintf(text, sizeof(text), " . ");
	}

	if (!is_stdout_tty) {
		printf("%-3.3s", text);
		return;
	}

	if (is_target) {
		printf("\x1b[1;30;43m%-3.3s\x1b[0m", text);
	} else if (used > 0) {
		printf("\x1b[1;36m%-3.3s\x1b[0m", text);
	} else if (cell->sub_count > 1) {
		printf("\x1b[33m%-3.3s\x1b[0m", text);
	} else {
		printf("\x1b[2m%-3.3s\x1b[0m", text);
	}
}

static void print_drawer_border(int sub_count)
{
	putchar('+');
	for (int s = 0; s < sub_count; s++) {
		printf("---------+");
	}
}

static void count_storage_usage(int *out_bins_used, int *out_slots_used, int *out_slots_total)
{
	int bins_used = 0;
	int slots_used = 0;
	int slots_total = 0;

	for (int l = 0; l < GRID_LAYERS; l++) {
		for (int r = 0; r < GRID_ROWS; r++) {
			for (int c = 0; c < GRID_COLS; c++) {
				const StorageCell *cell = &storage_grid[l][r][c];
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

	*out_bins_used = bins_used;
	*out_slots_used = slots_used;
	*out_slots_total = slots_total;
}

static void print_right_panel_line(int line_idx,
                                   int hl_col,
                                   int hl_row,
                                   int hl_layer,
                                   int hl_sub,
                                   const Component *hl_comp)
{
	int has_cell = is_valid_grid_coord(hl_col, hl_row, hl_layer);
	int yaw_deg = (int)llround(view_yaw * 180.0 / VIEW_PI) % 360;
	if (yaw_deg < 0) {
		yaw_deg += 360;
	}

	if (!has_cell) {
		int bins_used = 0, slots_used = 0, slots_total = 0;
		count_storage_usage(&bins_used, &slots_used, &slots_total);
		switch (line_idx) {
		case 0:
			if (hl_comp != NULL) {
				printf("Location: Unassigned");
			} else {
				printf("3D Matrix (%dx%dx%d)  Yaw:%3d deg [%s]",
				       GRID_COLS, GRID_ROWS, GRID_LAYERS, yaw_deg,
				       (is_stdout_tty && is_stdin_tty && spin_enabled) ? "SPIN" : "HOLD");
			}
			break;
		case 1:
			if (hl_comp != NULL) {
				printf("Item:     %.20s (%d %s)", hl_comp->name, hl_comp->quantity, hl_comp->unit);
			} else {
				printf("Used: %d/27 bins (%d/%d slots)", bins_used, slots_used, slots_total);
			}
			break;
		case 2:
			printf("Col 1 (L1-L3): 3 sub-sections/bin");
			break;
		case 3:
			printf("Cols 2-3:      1 single bin each");
			break;
		case 5:
			printf("Legend:");
			break;
		case 6:
			printf("  [*]/[*]  : Target bin (sub #)");
			break;
		case 7:
			printf("  1-3 / o  : Occupied bin");
			break;
		case 8:
			printf("  :        : Empty col-1 (3 subs)");
			break;
		case 9:
			printf("  .        : Empty single bin");
			break;
		case 11:
			printf("Rotate: [P] Spin  [[/]] Step  [0] Reset");
			break;
		default:
			break;
		}
		return;
	}

	const StorageCell *cell = &storage_grid[hl_layer - 1][hl_row - 1][hl_col - 1];
	int active_sub = (hl_sub >= 1 && hl_sub <= cell->sub_count) ? hl_sub : 1;
	const Component *shown_comp = cell->slots[active_sub - 1];
	if (hl_comp != NULL && hl_comp->grid_col == hl_col && hl_comp->grid_row == hl_row &&
	    hl_comp->grid_layer == hl_layer && hl_comp->sub_section == active_sub) {
		shown_comp = hl_comp;
	}
	const ComponentCategory *shown_cat = find_category_of_component(shown_comp);

	switch (line_idx) {
	case 0:
		if (cell->sub_count > 1) {
			printf("Bin (%d,%d,L%d %s)  [Sub %d/%d]",
			       hl_col, hl_row, hl_layer, layer_label(hl_layer),
			       active_sub, cell->sub_count);
		} else {
			printf("Bin (%d,%d,L%d %s)  [Single Bin]",
			       hl_col, hl_row, hl_layer, layer_label(hl_layer));
		}
		break;
	case 1: {
		const char *cls = (shown_cat != NULL) ? shown_cat->category_name : "Empty";
		printf("Class: %.22s  Yaw:%3d", cls, yaw_deg);
		break;
	}
	case 2:
		if (shown_comp != NULL) {
			printf("Item:  %.18s (%d %s)",
			       shown_comp->name, shown_comp->quantity, shown_comp->unit);
		} else {
			printf("Item:  (Empty slot)");
		}
		break;
	case 4:
		printf("Drawer (%d,%d,L%d) [%d sub%s]:",
		       hl_col, hl_row, hl_layer, cell->sub_count,
		       cell->sub_count == 1 ? "" : "s");
		break;
	case 5:
		printf("   ");
		print_drawer_border(cell->sub_count);
		break;
	case 6:
		printf("  /");
		for (int s = 0; s < cell->sub_count; s++) {
			const char *sname = cell->slots[s] != NULL ? cell->slots[s]->name : "empty";
			if (is_stdout_tty && (s + 1 == active_sub)) {
				printf("\x1b[1;33m %-7.7s \x1b[0m/", sname);
			} else if (is_stdout_tty && cell->slots[s] == NULL) {
				printf("\x1b[2m %-7.7s \x1b[0m/", sname);
			} else {
				printf(" %-7.7s /", sname);
			}
		}
		putchar('|');
		break;
	case 7:
		printf(" ");
		print_drawer_border(cell->sub_count);
		printf(" |");
		break;
	case 8:
		printf(" |");
		for (int s = 0; s < cell->sub_count; s++) {
			if (s + 1 == active_sub) {
				if (is_stdout_tty) {
					printf("\x1b[1;30;43m  [*%d*]  \x1b[0m", s + 1);
				} else {
					printf("  [*%d*]  ", s + 1);
				}
			} else {
				if (is_stdout_tty && cell->slots[s] == NULL) {
					printf("\x1b[2m   [%d]   \x1b[0m", s + 1);
				} else {
					printf("   [%d]   ", s + 1);
				}
			}
			putchar('|');
		}
		putchar('/');
		break;
	case 9:
		printf(" ");
		print_drawer_border(cell->sub_count);
		break;
	case 10:
		if (cell->sub_count > 1) {
			for (int s = 0; s < cell->sub_count; s++) {
				const char *nm = cell->slots[s] != NULL ? cell->slots[s]->name : "---";
				printf("%s%d:%.7s", s == 0 ? "" : " ", s + 1, nm);
			}
		} else {
			printf("[P] %s  [[/]] Rot  [0] Reset",
			       (is_stdout_tty && is_stdin_tty && spin_enabled) ? "Pause" : "Spin");
		}
		break;
	case 11:
		if (cell->sub_count > 1) {
			printf("[P] %s  [[/]] Rot  [0] Reset",
			       (is_stdout_tty && is_stdin_tty && spin_enabled) ? "Pause" : "Spin");
		}
		break;
	default:
		break;
	}
}

static void render_layer_slices(int hl_col, int hl_row, int hl_layer, int hl_sub)
{
	printf("   L1 (Bottom)          L2 (Middle)          L3 (Top)");
	if (is_stdout_tty) {
		printf("\x1b[K");
	}
	putchar('\n');

	printf("   +---+---+---+        +---+---+---+        +---+---+---+");
	if (is_stdout_tty) {
		printf("\x1b[K");
	}
	putchar('\n');

	for (int r = 0; r < GRID_ROWS; r++) {
		for (int l = 0; l < GRID_LAYERS; l++) {
			printf("%s%d|", (l == 0) ? " r" : "      r", r + 1);
			for (int c = 0; c < GRID_COLS; c++) {
				print_cabinet_cell(c + 1, r + 1, l + 1, hl_col, hl_row, hl_layer, hl_sub);
				putchar('|');
			}
		}
		if (is_stdout_tty) {
			printf("\x1b[K");
		}
		putchar('\n');
	}

	printf("   +---+---+---+        +---+---+---+        +---+---+---+");
	if (is_stdout_tty) {
		printf("\x1b[K");
	}
	putchar('\n');

	printf("    c1  c2  c3           c1  c2  c3           c1  c2  c3");
	if (is_stdout_tty) {
		printf("\x1b[K");
	}
	putchar('\n');
}

static void render_3d_locator(int hl_col, int hl_row, int hl_layer, int hl_sub,
                              const Component *hl_comp)
{
	if (hl_comp != NULL) {
		if (is_valid_grid_coord(hl_comp->grid_col, hl_comp->grid_row, hl_comp->grid_layer)) {
			hl_col = hl_comp->grid_col;
			hl_row = hl_comp->grid_row;
			hl_layer = hl_comp->grid_layer;
			hl_sub = hl_comp->sub_section;
		} else {
			hl_col = 0;
			hl_row = 0;
			hl_layer = 0;
			hl_sub = 0;
		}
	}

	char chars[VIEW_H][VIEW_W];
	unsigned char styles[VIEW_H][VIEW_W];
	render_cube_canvas(chars, styles, hl_col, hl_row, hl_layer, hl_sub);

	if (is_stdout_tty) {
		printf("\x1b[K\n");
	} else {
		putchar('\n');
	}

	for (int y = 0; y < VIEW_H; y++) {
		print_styled_canvas_row(chars, styles, y);
		printf("  ");
		print_right_panel_line(y, hl_col, hl_row, hl_layer, hl_sub, hl_comp);
		if (is_stdout_tty) {
			printf("\x1b[K");
		}
		putchar('\n');
	}

	render_layer_slices(hl_col, hl_row, hl_layer, hl_sub);
}

typedef void (*MenuPreviewFn)(int cursor, void *user_data);

/*
 * Renders an interactive menu with an optional live preview below the items
 * and returns:
 *   0 .. item_count - 1 : selected item index
 *  -1                   : back/cancel action
 *  -2                   : EOF on input
 */
static int run_menu_with_preview(const char *title,
                                 const char *subtitle,
                                 const char *const *items,
                                 int item_count,
                                 int *cursor,
                                 char *status_msg,
                                 MenuPreviewFn preview_fn,
                                 void *user_data)
{
	if (item_count <= 0) {
		return -1;
	}

	if (*cursor < 0 || *cursor >= item_count) {
		*cursor = 0;
	}

	int first_draw = 1;
	while (1) {
		if (is_stdout_tty) {
			if (first_draw) {
				printf("\x1b[2J\x1b[H");
				first_draw = 0;
			} else {
				printf("\x1b[H");
			}
		} else {
			printf("\n");
		}

		const char *eol = is_stdout_tty ? "\x1b[K\n" : "\n";
		printf("========================================%s", eol);
		printf("  %s%s", title, eol);
		printf("========================================%s", eol);
		if (subtitle != NULL && subtitle[0] != '\0') {
			printf("%s%s", subtitle, eol);
		}

		for (int i = 0; i < item_count; i++) {
			if (i == *cursor) {
				if (is_stdout_tty) {
					printf("  \x1b[1;36m>\x1b[0m \x1b[7m %s \x1b[0m%s", items[i], eol);
				} else {
					printf("  > %s\n", items[i]);
				}
			} else {
				printf("    %s%s", items[i], eol);
			}
		}

		if (preview_fn != NULL) {
			preview_fn(*cursor, user_data);
		}

		if (status_msg != NULL && status_msg[0] != '\0') {
			printf("%s  [Status] %s%s", eol, status_msg, eol);
		}

		if (preview_fn != NULL) {
			printf("%sControls: [W/S or Arrows] Move  [Enter/D] Select  [Q/A] Back  [P] Spin  [[/]] Rot  [0] Reset%s", eol, eol);
		} else {
			printf("%sControls: [Up/Down or W/S] Move  [Space/Right/D/Enter] Select  [Esc/Left/A/Q] Back%s", eol, eol);
		}
		if (is_stdout_tty) {
			printf("\x1b[J");
		}
		fflush(stdout);

		int timeout_ms = (preview_fn != NULL && is_stdout_tty && is_stdin_tty && spin_enabled)
		                     ? VIEW_SPIN_INTERVAL_MS
		                     : -1;
		MenuAction act = MENU_ACT_NONE;
		if (!wait_for_menu_action(timeout_ms, &act)) {
			view_yaw += VIEW_AUTO_SPIN_STEP;
			normalize_view_yaw();
			continue;
		}
		if (act == MENU_ACT_EOF) {
			return -2;
		}

		if (status_msg != NULL && act != MENU_ACT_NONE) {
			status_msg[0] = '\0';
		}

		switch (act) {
		case MENU_ACT_UP:
			*cursor = (*cursor - 1 + item_count) % item_count;
			break;
		case MENU_ACT_DOWN:
			*cursor = (*cursor + 1) % item_count;
			break;
		case MENU_ACT_SELECT:
			return *cursor;
		case MENU_ACT_BACK:
			return -1;
		case MENU_ACT_SPIN_TOGGLE:
			if (preview_fn != NULL) {
				handle_view_spin_key(KEY_SPIN_TOGGLE);
			}
			break;
		case MENU_ACT_SPIN_LEFT:
			if (preview_fn != NULL) {
				handle_view_spin_key(KEY_SPIN_LEFT);
			}
			break;
		case MENU_ACT_SPIN_RIGHT:
			if (preview_fn != NULL) {
				handle_view_spin_key(KEY_SPIN_RIGHT);
			}
			break;
		case MENU_ACT_SPIN_RESET:
			if (preview_fn != NULL) {
				handle_view_spin_key(KEY_SPIN_RESET);
			}
			break;
		case MENU_ACT_NONE:
		default:
			break;
		}
	}
}

static int run_menu(const char *title,
                    const char *subtitle,
                    const char *const *items,
                    int item_count,
                    int *cursor,
                    char *status_msg)
{
	return run_menu_with_preview(title, subtitle, items, item_count, cursor,
	                             status_msg, NULL, NULL);
}

static int count_categories(void)
{
	int count = 0;
	for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
		count++;
	}
	return count;
}

static int count_components(const ComponentCategory *cat)
{
	int count = 0;
	for (Component *c = cat->components; c != NULL; c = c->next) {
		count++;
	}
	return count;
}

static char *format_component_menu_label(const ComponentCategory *cat,
                                         const Component *c,
                                         int include_category)
{
	char loc_buf[40];
	if (is_valid_grid_coord(c->grid_col, c->grid_row, c->grid_layer)) {
		if (c->sub_total > 1) {
			snprintf(loc_buf, sizeof(loc_buf), "[%d,%d,L%d S%d/%d]",
			         c->grid_col, c->grid_row, c->grid_layer,
			         c->sub_section, c->sub_total);
		} else {
			snprintf(loc_buf, sizeof(loc_buf), "[%d,%d,L%d]",
			         c->grid_col, c->grid_row, c->grid_layer);
		}
	} else {
		snprintf(loc_buf, sizeof(loc_buf), "[Unassigned]");
	}

	if (include_category && cat != NULL) {
		return format_string("[%s] %s (%d %s) %s",
		                     cat->category_name, c->name, c->quantity, c->unit, loc_buf);
	}
	return format_string("%s -> Qty: %d %s  %s", c->name, c->quantity, c->unit, loc_buf);
}

static void preview_main_overview(int cursor, void *user_data)
{
	(void)cursor;
	(void)user_data;
	render_3d_locator(0, 0, 0, 0, NULL);
}

static void preview_category_component(int cursor, void *user_data)
{
	ComponentCategory *cat = (ComponentCategory *)user_data;
	Component *comp = get_component_by_index(cat, cursor);
	render_3d_locator(0, 0, 0, 0, comp);
}

static void preview_single_component(int cursor, void *user_data)
{
	(void)cursor;
	const Component *comp = (const Component *)user_data;
	render_3d_locator(0, 0, 0, 0, comp);
}

static int prompt_assign_component_location(Component *comp,
                                            const ComponentCategory *cat,
                                            int *eof)
{
	*eof = 0;
	terminal_set_canonical_mode();

	while (1) {
		int valid_existing = is_valid_grid_coord(comp->grid_col, comp->grid_row, comp->grid_layer);
		render_3d_locator(comp->grid_col, comp->grid_row, comp->grid_layer, comp->sub_section,
		                  valid_existing ? comp : NULL);

		int def_col = 1, def_row = 1, def_layer = 1, def_sub = 1, def_total = 1;
		if (valid_existing) {
			def_col = comp->grid_col;
			def_row = comp->grid_row;
			def_layer = comp->grid_layer;
			def_sub = comp->sub_section >= 1 ? comp->sub_section : 1;
			def_total = storage_grid[def_layer - 1][def_row - 1][def_col - 1].sub_count;
		} else if (!find_next_free_slot(cat->category_name, &def_col, &def_row,
		                                &def_layer, &def_sub, &def_total)) {
			def_col = 1;
			def_row = 1;
			def_layer = 1;
			def_sub = 1;
			def_total = storage_grid[0][0][0].sub_count;
		}

		printf("\n--- Assign 3D Grid Location for '%s' ---\n", comp->name);
		printf("(Note: Column 1 has %d sub-sections on all %d layers; Columns 2-%d are single bins.)\n",
		       MAX_SUBSECTIONS, GRID_LAYERS, GRID_COLS);

		char prompt[LINE_BUF_SIZE];
		int col = def_col;
		snprintf(prompt, sizeof(prompt), "Grid Column (1-%d) [Enter=%d]: ", GRID_COLS, def_col);
		if (!read_int_in_range_default(prompt, def_col, 1, GRID_COLS, &col, eof)) {
			return 0;
		}

		int row = def_row;
		snprintf(prompt, sizeof(prompt), "Grid Row (1-%d) [Enter=%d]: ", GRID_ROWS, def_row);
		if (!read_int_in_range_default(prompt, def_row, 1, GRID_ROWS, &row, eof)) {
			return 0;
		}

		int layer = def_layer;
		snprintf(prompt, sizeof(prompt), "Grid Layer (1=Bot .. %d=Top) [Enter=%d]: ",
		         GRID_LAYERS, def_layer);
		if (!read_int_in_range_default(prompt, def_layer, 1, GRID_LAYERS, &layer, eof)) {
			return 0;
		}

		StorageCell *cell = &storage_grid[layer - 1][row - 1][col - 1];
		int sub_total = cell->sub_count;

		int sub = 1;
		if (sub_total > 1) {
			int suggested_sub = 1;
			if (comp->grid_col == col && comp->grid_row == row && comp->grid_layer == layer &&
			    comp->sub_section >= 1 && comp->sub_section <= sub_total) {
				suggested_sub = comp->sub_section;
			} else {
				for (int s = 0; s < sub_total; s++) {
					if (cell->slots[s] == NULL) {
						suggested_sub = s + 1;
						break;
					}
				}
			}
			snprintf(prompt, sizeof(prompt), "Sub-section slot in (%d,%d,L%d) (1-%d) [Enter=%d]: ",
			         col, row, layer, sub_total, suggested_sub);
			if (!read_int_in_range_default(prompt, suggested_sub, 1, sub_total, &sub, eof)) {
				return 0;
			}
		}

		Component *occupant = cell->slots[sub - 1];
		if (occupant != NULL && occupant != comp) {
			printf("Slot (%d,%d,L%d) sub %d/%d is currently occupied by '%s'.\n",
			       col, row, layer, sub, sub_total, occupant->name);
			char confirm[LINE_BUF_SIZE];
			if (!read_line("Replace existing occupant (it will become unassigned)? [y/N]: ",
			               confirm, sizeof(confirm))) {
				*eof = 1;
				return 0;
			}
			if (confirm[0] != 'y' && confirm[0] != 'Y') {
				continue;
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
		comp->sub_total = sub_total;
		rebuild_storage_grid();
		return 1;
	}
}

static int handle_component_actions(ComponentCategory *cat,
                                    Component *comp,
                                    char *status_msg,
                                    size_t status_size)
{
	const char *const actions[] = {
		"Update quantity",
		"Change 3D location / sub-section",
		"Back"
	};
	int cursor = 0;

	while (1) {
		char *title = format_string("%s > %s", cat->category_name, comp->name);
		char *subtitle = format_string("Current stock: %d %s", comp->quantity, comp->unit);
		int choice = run_menu_with_preview(title, subtitle, actions, 3, &cursor,
		                                   status_msg, preview_single_component, comp);
		free(title);
		free(subtitle);

		if (choice == -2) {
			return -1;
		}
		if (choice == -1 || choice == 2) {
			return 0;
		}

		if (choice == 0) {
			terminal_set_canonical_mode();
			printf("\nModifying [%s]\n", comp->name);

			char prompt[LINE_BUF_SIZE];
			snprintf(prompt, sizeof(prompt), "Enter new quantity (%s): ", comp->unit);

			int new_qty = 0;
			int eof = 0;
			if (read_int(prompt, &new_qty, &eof)) {
				comp->quantity = new_qty;
				save_database();
				snprintf(status_msg, status_size, "Updated '%s' to %d %s!",
				         comp->name, new_qty, comp->unit);
			} else {
				if (eof) {
					return -1;
				}
				snprintf(status_msg, status_size, "Invalid value entered. Quantity unchanged.");
			}
		} else if (choice == 1) {
			int eof = 0;
			if (!prompt_assign_component_location(comp, cat, &eof)) {
				if (eof) {
					return -1;
				}
				snprintf(status_msg, status_size, "Location unchanged.");
			} else {
				save_database();
				if (comp->sub_total > 1) {
					snprintf(status_msg, status_size,
					         "Moved '%s' to (%d,%d,L%d) sub %d/%d.",
					         comp->name, comp->grid_col, comp->grid_row,
					         comp->grid_layer, comp->sub_section, comp->sub_total);
				} else {
					snprintf(status_msg, status_size,
					         "Moved '%s' to (%d,%d,L%d).",
					         comp->name, comp->grid_col, comp->grid_row,
					         comp->grid_layer);
				}
			}
		}
	}
}

static int handle_add_menu(char *status_msg, size_t status_size)
{
	int cat_count = count_categories();
	int total_items = cat_count + 2;
	char **labels = malloc((size_t)total_items * sizeof(char *));
	if (labels == NULL) {
		fprintf(stderr, "Out of memory!\n");
		exit(10);
	}

	int idx = 0;
	for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
		labels[idx++] = format_string("Add to existing category: %s", cat->category_name);
	}
	labels[idx++] = copy_string("Create a BRAND NEW category");
	labels[idx++] = copy_string("Back to main menu");

	int cursor = 0;
	int choice = run_menu("Add Menu", NULL, (const char *const *)labels, total_items, &cursor, status_msg);
	free_string_array(labels, total_items);

	if (choice == -2) {
		return -1;
	}
	if (choice == -1 || choice == cat_count + 1) {
		return 0;
	}

	ComponentCategory *target_cat = NULL;
	if (choice >= 0 && choice < cat_count) {
		target_cat = get_category_by_index(choice);
	} else if (choice == cat_count) {
		terminal_set_canonical_mode();
		printf("\n--- Create New Category ---\n");
		char cat_name[LINE_BUF_SIZE];
		if (!read_nonempty_csv_field("Enter new category name: ", cat_name, sizeof(cat_name))) {
			return -1;
		}
		target_cat = get_category(cat_name);
		if (target_cat != NULL) {
			printf("Category '%s' already exists; adding component to it.\n", cat_name);
		} else {
			target_cat = add_category(cat_name);
		}
	}

	if (target_cat == NULL) {
		return 0;
	}

	terminal_set_canonical_mode();
	printf("\nAdding component to '%s'\n", target_cat->category_name);

	char comp_name[LINE_BUF_SIZE];
	if (!read_nonempty_csv_field("Enter component name: ", comp_name, sizeof(comp_name))) {
		return -1;
	}

	int qty = 0;
	int eof = 0;
	while (!read_int("Enter initial quantity: ", &qty, &eof)) {
		if (eof) {
			return -1;
		}
		printf("Invalid quantity. Please enter an integer.\n");
	}

	char unit[LINE_BUF_SIZE];
	if (!read_nonempty_csv_field("Enter unit (e.g., Ohms, Henries, In Stock): ", unit, sizeof(unit))) {
		return -1;
	}

	Component *created = add_component(target_cat, comp_name, qty, unit);
	if (!prompt_assign_component_location(created, target_cat, &eof)) {
		if (eof) {
			return -1;
		}
		rebuild_storage_grid();
	}

	save_database();
	if (is_valid_grid_coord(created->grid_col, created->grid_row, created->grid_layer)) {
		if (created->sub_total > 1) {
			snprintf(status_msg, status_size,
			         "Added '%s' (%d %s) to '%s' at (%d,%d,L%d) sub %d/%d.",
			         comp_name, qty, unit, target_cat->category_name,
			         created->grid_col, created->grid_row, created->grid_layer,
			         created->sub_section, created->sub_total);
		} else {
			snprintf(status_msg, status_size,
			         "Added '%s' (%d %s) to '%s' at (%d,%d,L%d).",
			         comp_name, qty, unit, target_cat->category_name,
			         created->grid_col, created->grid_row, created->grid_layer);
		}
	} else {
		snprintf(status_msg, status_size, "Added '%s' (%d %s) to '%s'.",
		         comp_name, qty, unit, target_cat->category_name);
	}
	return 0;
}

static int handle_modify_category(ComponentCategory *selected_cat, char *status_msg, size_t status_size)
{
	int cursor = 0;

	while (1) {
		int comp_count = count_components(selected_cat);
		int total_items = comp_count + 1;
		char **labels = malloc((size_t)total_items * sizeof(char *));
		if (labels == NULL) {
			fprintf(stderr, "Out of memory!\n");
			exit(10);
		}

		int idx = 0;
		for (Component *c = selected_cat->components; c != NULL; c = c->next) {
			labels[idx++] = format_component_menu_label(selected_cat, c, 0);
		}
		labels[idx++] = copy_string("Back to Categories");

		const char *subtitle = comp_count == 0 ? "(No components in this category)" : "Select a component:";
		int choice = run_menu_with_preview(selected_cat->category_name, subtitle,
		                                   (const char *const *)labels, total_items,
		                                   &cursor, status_msg,
		                                   preview_category_component, selected_cat);
		free_string_array(labels, total_items);

		if (choice == -2) {
			return -1;
		}
		if (choice == -1 || choice == comp_count) {
			return 0;
		}

		Component *selected_comp = get_component_by_index(selected_cat, choice);
		if (selected_comp == NULL) {
			continue;
		}

		if (handle_component_actions(selected_cat, selected_comp, status_msg, status_size) == -1) {
			return -1;
		}
	}
}

static int handle_modify_menu(char *status_msg, size_t status_size)
{
	if (catalog == NULL) {
		snprintf(status_msg, status_size, "No categories in catalog yet.");
		return 0;
	}

	int cursor = 0;

	while (1) {
		int cat_count = count_categories();
		int total_items = cat_count + 1;
		char **labels = malloc((size_t)total_items * sizeof(char *));
		if (labels == NULL) {
			fprintf(stderr, "Out of memory!\n");
			exit(10);
		}

		int idx = 0;
		for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
			labels[idx++] = copy_string(cat->category_name);
		}
		labels[idx++] = copy_string("Back to main menu");

		int choice = run_menu("Modify Category", "Select a category:",
		                      (const char *const *)labels, total_items, &cursor, status_msg);
		free_string_array(labels, total_items);

		if (choice == -2) {
			return -1;
		}
		if (choice == -1 || choice == cat_count) {
			return 0;
		}

		ComponentCategory *selected_cat = get_category_by_index(choice);
		if (selected_cat == NULL) {
			continue;
		}

		if (handle_modify_category(selected_cat, status_msg, status_size) == -1) {
			return -1;
		}
	}
}

typedef struct {
	ComponentCategory *cat;
	Component *comp;
} ComponentEntry;

typedef struct {
	const ComponentEntry *entries;
	int count;
} ComponentEntryList;

static void preview_component_entry_list(int cursor, void *user_data)
{
	const ComponentEntryList *list = (const ComponentEntryList *)user_data;
	if (cursor >= 0 && cursor < list->count) {
		render_3d_locator(0, 0, 0, 0, list->entries[cursor].comp);
	} else {
		render_3d_locator(0, 0, 0, 0, NULL);
	}
}

static int browse_components_list(const char *filter, char *status_msg, size_t status_size)
{
	int cursor = 0;

	while (1) {
		int capacity = 0;
		for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
			for (Component *c = cat->components; c != NULL; c = c->next) {
				if (filter == NULL || str_contains_ci(c->name, filter) ||
				    str_contains_ci(cat->category_name, filter)) {
					capacity++;
				}
			}
		}

		if (capacity == 0) {
			snprintf(status_msg, status_size,
			         filter != NULL ? "No components matched '%s'." : "No components in catalog yet.",
			         filter != NULL ? filter : "");
			return 0;
		}

		ComponentEntry *entries = malloc((size_t)capacity * sizeof(ComponentEntry));
		char **labels = malloc((size_t)(capacity + 1) * sizeof(char *));
		if (entries == NULL || labels == NULL) {
			fprintf(stderr, "Out of memory!\n");
			exit(10);
		}

		int idx = 0;
		for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
			for (Component *c = cat->components; c != NULL; c = c->next) {
				if (filter == NULL || str_contains_ci(c->name, filter) ||
				    str_contains_ci(cat->category_name, filter)) {
					entries[idx].cat = cat;
					entries[idx].comp = c;
					labels[idx] = format_component_menu_label(cat, c, 1);
					idx++;
				}
			}
		}
		labels[idx] = copy_string("Back");

		ComponentEntryList list_ctx = { entries, idx };
		char *title = filter != NULL
		                  ? format_string("Search Results: \"%s\"", filter)
		                  : copy_string("Locate Component (All Items)");
		int choice = run_menu_with_preview(title, "Move cursor to highlight location in 3D:",
		                                   (const char *const *)labels, idx + 1,
		                                   &cursor, status_msg,
		                                   preview_component_entry_list, &list_ctx);
		free(title);
		free_string_array(labels, idx + 1);

		if (choice == -2) {
			free(entries);
			return -1;
		}
		if (choice == -1 || choice == idx) {
			free(entries);
			return 0;
		}

		ComponentCategory *chosen_cat = entries[choice].cat;
		Component *chosen_comp = entries[choice].comp;
		free(entries);

		if (handle_component_actions(chosen_cat, chosen_comp, status_msg, status_size) == -1) {
			return -1;
		}
	}
}

static int run_grid_explorer(void)
{
	int col = 1;
	int row = 1;
	int layer = 1;
	int sub = 1;
	int first_draw = 1;

	while (1) {
		StorageCell *cell = &storage_grid[layer - 1][row - 1][col - 1];
		if (sub < 1 || sub > cell->sub_count) {
			sub = 1;
		}

		const char *eol = is_stdout_tty ? "\x1b[K\n" : "\n";
		if (is_stdout_tty) {
			if (first_draw) {
				printf("\x1b[2J\x1b[H");
				first_draw = 0;
			} else {
				printf("\x1b[H");
			}
		} else {
			printf("\n");
		}

		printf("========================================%s", eol);
		printf("  3D Matrix Explorer (%dx%dx%d)%s", GRID_COLS, GRID_ROWS, GRID_LAYERS, eol);
		printf("========================================%s", eol);

		render_3d_locator(col, row, layer, sub, NULL);

		printf("%sBin (%d,%d,L%d %s) Contents:%s", eol, col, row, layer, layer_label(layer), eol);
		for (int s = 0; s < cell->sub_count; s++) {
			Component *c = cell->slots[s];
			const char *marker = (s + 1 == sub) ? ">" : " ";
			if (c != NULL) {
				const ComponentCategory *cat = find_category_of_component(c);
				printf("  %s Sub %d/%d: [%s] %s (%d %s)%s",
				       marker, s + 1, cell->sub_count,
				       cat != NULL ? cat->category_name : "Unknown",
				       c->name, c->quantity, c->unit, eol);
			} else {
				printf("  %s Sub %d/%d: (empty)%s", marker, s + 1, cell->sub_count, eol);
			}
		}

		printf("%sControls: [Arrows/WASD] Bin  [E/C or +/-/PgUp/PgDn] Layer  [1/2/3/Tab] Sub%s", eol, eol);
		printf("          [P] Spin/Pause  [[/]] Rotate  [0] Reset View  [Q/Esc] Back%s", eol);
		if (is_stdout_tty) {
			printf("\x1b[J");
		}
		fflush(stdout);

		int timeout_ms = (is_stdout_tty && is_stdin_tty && spin_enabled)
		                     ? VIEW_SPIN_INTERVAL_MS
		                     : -1;
		InputKey key = KEY_NONE;
		if (!wait_for_input_key(timeout_ms, &key)) {
			view_yaw += VIEW_AUTO_SPIN_STEP;
			normalize_view_yaw();
			continue;
		}
		switch (key) {
		case KEY_EOF:
			return -1;
		case KEY_UP:
			row = (row - 2 + GRID_ROWS) % GRID_ROWS + 1;
			sub = 1;
			break;
		case KEY_DOWN:
			row = (row % GRID_ROWS) + 1;
			sub = 1;
			break;
		case KEY_LEFT:
			col = (col - 2 + GRID_COLS) % GRID_COLS + 1;
			sub = 1;
			break;
		case KEY_RIGHT:
			col = (col % GRID_COLS) + 1;
			sub = 1;
			break;
		case KEY_LAYER_UP:
			layer = (layer % GRID_LAYERS) + 1;
			sub = 1;
			break;
		case KEY_LAYER_DOWN:
			layer = (layer - 2 + GRID_LAYERS) % GRID_LAYERS + 1;
			sub = 1;
			break;
		case KEY_1:
			sub = 1;
			break;
		case KEY_2:
			if (cell->sub_count >= 2) {
				sub = 2;
			}
			break;
		case KEY_3:
			if (cell->sub_count >= 3) {
				sub = 3;
			}
			break;
		case KEY_TAB:
		case KEY_SELECT:
			sub = (sub % cell->sub_count) + 1;
			break;
		case KEY_SPIN_TOGGLE:
		case KEY_SPIN_LEFT:
		case KEY_SPIN_RIGHT:
		case KEY_SPIN_RESET:
			handle_view_spin_key(key);
			break;
		case KEY_BACK:
			return 0;
		case KEY_NONE:
		default:
			break;
		}
	}
}

static int handle_locate_menu(char *status_msg, size_t status_size)
{
	const char *const items[] = {
		"Browse all components (live 3D highlight)",
		"Search component by name",
		"Explore 3D cabinet grid directly",
		"Back to main menu"
	};
	int cursor = 0;

	while (1) {
		int choice = run_menu_with_preview("Locate Component (3D Map)",
		                                   "Choose how to locate a component:",
		                                   items, 4, &cursor, status_msg,
		                                   preview_main_overview, NULL);
		if (choice == -2) {
			return -1;
		}
		if (choice == -1 || choice == 3) {
			return 0;
		}

		if (choice == 0) {
			if (browse_components_list(NULL, status_msg, status_size) == -1) {
				return -1;
			}
		} else if (choice == 1) {
			terminal_set_canonical_mode();
			char query[LINE_BUF_SIZE];
			printf("\n--- Search Component ---\n");
			if (!read_line("Enter component or category name to search: ", query, sizeof(query))) {
				return -1;
			}
			if (query[0] == '\0') {
				snprintf(status_msg, status_size, "Search cancelled.");
				continue;
			}
			if (browse_components_list(query, status_msg, status_size) == -1) {
				return -1;
			}
		} else if (choice == 2) {
			if (run_grid_explorer() == -1) {
				return -1;
			}
		}
	}
}

int main(void)
{
	terminal_init();
	init_storage_grid_defaults();
	read_database();

	const char *const main_items[] = {
		"Add a new component or category",
		"Modify an existing category",
		"Locate a component (3D Map)",
		"Exit Program"
	};
	int cursor = 0;
	char status_msg[LINE_BUF_SIZE] = "";

	while (1) {
		int choice = run_menu_with_preview("Component Catalog", NULL, main_items, 4,
		                                   &cursor, status_msg,
		                                   preview_main_overview, NULL);
		if (choice < 0 || choice == 3) {
			break;
		}

		if (choice == 0) {
			if (handle_add_menu(status_msg, sizeof(status_msg)) == -1) {
				break;
			}
		} else if (choice == 1) {
			if (handle_modify_menu(status_msg, sizeof(status_msg)) == -1) {
				break;
			}
		} else if (choice == 2) {
			if (handle_locate_menu(status_msg, sizeof(status_msg)) == -1) {
				break;
			}
		}
	}

	terminal_set_canonical_mode();
	save_database();
	free_catalog();
	printf("\nExiting Program. Goodbye!\n");
	return 0;
}
