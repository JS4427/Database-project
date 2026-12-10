#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <limits.h>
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

typedef struct component {
	struct component *next;
	char *name;
	int quantity;
	char *unit;
} Component;

typedef struct category {
	struct category *next;
	char *category_name;
	Component *components;
} ComponentCategory;

static ComponentCategory *catalog = NULL;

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

static void free_catalog(void)
{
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

static void save_database(void)
{
	FILE *f = fopen(DB_FILE, "w");
	if (f == NULL) {
		printf("Failed to open database for writing!\n");
		exit(1);
	}

	for (ComponentCategory *cc = catalog; cc != NULL; cc = cc->next) {
		for (Component *cm = cc->components; cm != NULL; cm = cm->next) {
			fprintf(f, "%s,%s,%d,%s\n", cc->category_name, cm->name, cm->quantity, cm->unit);
		}
	}

	fclose(f);
}

static void read_database(void)
{
	FILE *f = fopen(DB_FILE, "r");
	if (f == NULL) {
		printf("Failed to open database for reading\n");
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

		char *endptr = NULL;
		errno = 0;
		long parsed_qty = strtol(qty_str, &endptr, 10);
		if (errno != 0 || endptr == qty_str || *endptr != '\0' ||
		    parsed_qty < INT_MIN || parsed_qty > INT_MAX) {
			continue;
		}

		ComponentCategory *cat = get_category(ct_name);
		if (cat == NULL) {
			cat = add_category(ct_name);
		}

		add_component(cat, cm_name, (int)parsed_qty, unit);
	}

	fclose(f);
}

typedef enum {
	MENU_ACT_NONE = 0,
	MENU_ACT_UP,
	MENU_ACT_DOWN,
	MENU_ACT_SELECT,
	MENU_ACT_BACK,
	MENU_ACT_EOF
} MenuAction;

static struct termios orig_termios;
static int is_stdin_tty = 0;
static int is_stdout_tty = 0;
static int raw_mode_active = 0;

static void terminal_restore(void)
{
	if (is_stdin_tty && raw_mode_active) {
		tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
		raw_mode_active = 0;
	}
}

static void terminal_signal_handler(int sig)
{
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
	}
}

static void terminal_set_canonical_mode(void)
{
	if (!is_stdin_tty || !raw_mode_active) {
		return;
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
static MenuAction read_menu_action(void)
{
	terminal_set_raw_mode();

	unsigned char c = 0;
	if (!read_byte_blocking(&c)) {
		return MENU_ACT_EOF;
	}

	if (c == '\x1b') {
		if (!has_pending_input(30)) {
			return MENU_ACT_BACK;
		}

		unsigned char c2 = 0;
		if (!read_byte_blocking(&c2)) {
			return MENU_ACT_EOF;
		}

		if (c2 == '[' || c2 == 'O') {
			if (!has_pending_input(30)) {
				return MENU_ACT_NONE;
			}

			unsigned char c3 = 0;
			if (!read_byte_blocking(&c3)) {
				return MENU_ACT_EOF;
			}

			if (c3 >= '0' && c3 <= '9') {
				/* Drain extended CSI sequence (e.g. \x1b[1;5A or \x1b[5~) */
				while (has_pending_input(10)) {
					unsigned char ext = 0;
					if (!read_byte_blocking(&ext)) {
						return MENU_ACT_EOF;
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
				return MENU_ACT_UP;
			case 'B':
				return MENU_ACT_DOWN;
			case 'C':
				return MENU_ACT_SELECT;
			case 'D':
				return MENU_ACT_BACK;
			default:
				return MENU_ACT_NONE;
			}
		}

		return MENU_ACT_NONE;
	}

	switch (c) {
	case 'w':
	case 'W':
	case 'k':
	case 'K':
		return MENU_ACT_UP;
	case 's':
	case 'S':
	case 'j':
	case 'J':
		return MENU_ACT_DOWN;
	case ' ':
	case 'd':
	case 'D':
	case '\n':
	case '\r':
		return MENU_ACT_SELECT;
	case 'a':
	case 'A':
	case 'q':
	case 'Q':
	case '\b':
	case 127:
		return MENU_ACT_BACK;
	default:
		return MENU_ACT_NONE;
	}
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

/*
 * Renders an interactive menu and returns:
 *   0 .. item_count - 1 : selected item index
 *  -1                   : back/cancel action
 *  -2                   : EOF on input
 */
static int run_menu(const char *title,
                    const char *subtitle,
                    const char *const *items,
                    int item_count,
                    int *cursor,
                    char *status_msg)
{
	if (item_count <= 0) {
		return -1;
	}

	if (*cursor < 0 || *cursor >= item_count) {
		*cursor = 0;
	}

	while (1) {
		if (is_stdout_tty) {
			printf("\x1b[2J\x1b[H");
		} else {
			printf("\n");
		}

		printf("========================================\n");
		printf("  %s\n", title);
		printf("========================================\n");
		if (subtitle != NULL && subtitle[0] != '\0') {
			printf("%s\n", subtitle);
		}

		for (int i = 0; i < item_count; i++) {
			if (i == *cursor) {
				if (is_stdout_tty) {
					printf("  \x1b[1;36m>\x1b[0m \x1b[7m %s \x1b[0m\n", items[i]);
				} else {
					printf("  > %s\n", items[i]);
				}
			} else {
				printf("    %s\n", items[i]);
			}
		}

		if (status_msg != NULL && status_msg[0] != '\0') {
			printf("\n  [Status] %s\n", status_msg);
		}

		printf("\nControls: [Up/Down or W/S] Move  [Space/Right/D/Enter] Select  [Esc/Left/A/Q] Back\n");
		fflush(stdout);

		MenuAction act = read_menu_action();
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
		case MENU_ACT_NONE:
		default:
			break;
		}
	}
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

	add_component(target_cat, comp_name, qty, unit);
	save_database();
	snprintf(status_msg, status_size, "Added '%s' (%d %s) to '%s'.",
	         comp_name, qty, unit, target_cat->category_name);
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
			labels[idx++] = format_string("%s -> Quantity: %d %s", c->name, c->quantity, c->unit);
		}
		labels[idx++] = copy_string("Back to Categories");

		const char *subtitle = comp_count == 0 ? "(No components in this category)" : "Select a component:";
		int choice = run_menu(selected_cat->category_name, subtitle,
		                      (const char *const *)labels, total_items, &cursor, status_msg);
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

		terminal_set_canonical_mode();
		printf("\nModifying [%s]\n", selected_comp->name);

		char prompt[LINE_BUF_SIZE];
		snprintf(prompt, sizeof(prompt), "Enter new quantity (%s): ", selected_comp->unit);

		int new_qty = 0;
		int eof = 0;
		if (read_int(prompt, &new_qty, &eof)) {
			selected_comp->quantity = new_qty;
			save_database();
			snprintf(status_msg, status_size, "Updated '%s' to %d %s!",
			         selected_comp->name, new_qty, selected_comp->unit);
		} else {
			if (eof) {
				return -1;
			}
			snprintf(status_msg, status_size, "Invalid value entered. Quantity unchanged.");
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

int main(void)
{
	terminal_init();
	read_database();

	const char *const main_items[] = {
		"Add a new component or category",
		"Modify an existing category",
		"Exit Program"
	};
	int cursor = 0;
	char status_msg[LINE_BUF_SIZE] = "";

	while (1) {
		int choice = run_menu("Component Catalog", NULL, main_items, 3, &cursor, status_msg);
		if (choice < 0 || choice == 2) {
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
		}
	}

	terminal_set_canonical_mode();
	save_database();
	free_catalog();
	printf("\nExiting Program. Goodbye!\n");
	return 0;
}
