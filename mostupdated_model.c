#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static int read_line(const char *prompt, char *buf, size_t size)
{
	printf("%s", prompt);
	if (fgets(buf, (int)size, stdin) == NULL) {
		return 0;
	}

	size_t len = strlen(buf);
	if (len > 0 && buf[len - 1] == '\n') {
		buf[len - 1] = '\0';
		if (len >= 2 && buf[len - 2] == '\r') {
			buf[len - 2] = '\0';
		}
	} else {
		int ch;
		while ((ch = getchar()) != '\n' && ch != EOF) {
		}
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

static int list_categories(const char *prefix)
{
	int count = 0;
	for (ComponentCategory *cat = catalog; cat != NULL; cat = cat->next) {
		printf("[%d] %s%s\n", count + 1, prefix, cat->category_name);
		count++;
	}
	return count;
}

static int list_components(ComponentCategory *cat)
{
	int count = 0;
	for (Component *c = cat->components; c != NULL; c = c->next) {
		printf("[%d] %s -> Quantity: %d %s\n", count + 1, c->name, c->quantity, c->unit);
		count++;
	}
	return count;
}

static void handle_add_menu(void)
{
	printf("\n==== Add Menu ====\n");
	int cat_count = list_categories("Add to existing category: ");
	printf("[%d] Create a BRAND NEW category\n", cat_count + 1);
	printf("[0] Back to main menu\n");

	int add_choice = 0;
	int eof = 0;
	if (!read_int("Select Option: ", &add_choice, &eof)) {
		if (!eof) {
			printf("Invalid Input.\n");
		}
		return;
	}

	if (add_choice == 0) {
		return;
	}

	ComponentCategory *target_cat = NULL;
	if (add_choice >= 1 && add_choice <= cat_count) {
		target_cat = get_category_by_index(add_choice - 1);
	} else if (add_choice == cat_count + 1) {
		char cat_name[LINE_BUF_SIZE];
		if (!read_nonempty_csv_field("Enter new category name: ", cat_name, sizeof(cat_name))) {
			return;
		}
		target_cat = get_category(cat_name);
		if (target_cat != NULL) {
			printf("Category '%s' already exists; adding component to it.\n", cat_name);
		} else {
			target_cat = add_category(cat_name);
		}
	} else {
		printf("Invalid Selection.\n");
		return;
	}

	char comp_name[LINE_BUF_SIZE];
	if (!read_nonempty_csv_field("Enter component name: ", comp_name, sizeof(comp_name))) {
		return;
	}

	int qty = 0;
	while (!read_int("Enter initial quantity: ", &qty, &eof)) {
		if (eof) {
			return;
		}
		printf("Invalid quantity. Please enter an integer.\n");
	}

	char unit[LINE_BUF_SIZE];
	if (!read_nonempty_csv_field("Enter unit (e.g., Ohms, Henries, In Stock): ", unit, sizeof(unit))) {
		return;
	}

	add_component(target_cat, comp_name, qty, unit);
	save_database();
	printf("Added '%s' (%d %s) to '%s'.\n", comp_name, qty, unit, target_cat->category_name);
}

static void handle_modify_category(ComponentCategory *selected_cat)
{
	while (!feof(stdin)) {
		printf("\n--- %s ---\n", selected_cat->category_name);
		int comp_count = list_components(selected_cat);
		if (comp_count == 0) {
			printf("(No components in this category)\n");
		}
		printf("[0] Back to Categories\n");

		int choice = 0;
		int eof = 0;
		if (!read_int("Select a Component Number: ", &choice, &eof)) {
			if (eof) {
				break;
			}
			printf("Invalid Input.\n");
			continue;
		}

		if (choice == 0) {
			break;
		}

		Component *selected_comp = get_component_by_index(selected_cat, choice - 1);
		if (selected_comp == NULL) {
			printf("Invalid Component Selection... Try Again.\n");
			continue;
		}

		printf("\nModifying [%s]\n", selected_comp->name);
		printf("Enter new quantity (%s): ", selected_comp->unit);

		int new_qty = 0;
		if (read_int("", &new_qty, &eof)) {
			selected_comp->quantity = new_qty;
			save_database();
			printf("Successfully updated to %d %s!\n", new_qty, selected_comp->unit);
		} else {
			if (eof) {
				break;
			}
			printf("Invalid Value Entered.\n");
		}
	}
}

static void handle_modify_menu(void)
{
	while (!feof(stdin)) {
		if (catalog == NULL) {
			printf("\nNo categories in catalog yet.\n");
			return;
		}

		printf("\nSelect Category to Modify:\n");
		list_categories("");
		printf("[0] Return to main menu\n");

		int cat_choice = 0;
		int eof = 0;
		if (!read_int("Select Category Number: ", &cat_choice, &eof)) {
			if (eof) {
				break;
			}
			printf("Invalid input...\n");
			continue;
		}

		if (cat_choice == 0) {
			break;
		}

		ComponentCategory *selected_cat = get_category_by_index(cat_choice - 1);
		if (selected_cat == NULL) {
			printf("Invalid Category Selection\n");
			continue;
		}

		handle_modify_category(selected_cat);
	}
}

int main(void)
{
	read_database();

	int running = 1;
	while (running && !feof(stdin)) {
		printf("\n=========================\n");
		printf("     Component Catalog   \n");
		printf("=========================\n");
		printf("[1] Add a new component or category\n");
		printf("[2] Modify an existing category\n");
		printf("[0] Exit Program\n");

		int choice = 0;
		int eof = 0;
		if (!read_int("Select Option: ", &choice, &eof)) {
			if (eof) {
				break;
			}
			printf("Invalid Input, please enter a number.\n");
			continue;
		}

		if (choice == 0) {
			running = 0;
		} else if (choice == 1) {
			handle_add_menu();
		} else if (choice == 2) {
			handle_modify_menu();
		} else {
			printf("Invalid selection. Please choose 0, 1, or 2.\n");
		}
	}

	save_database();
	free_catalog();
	printf("Exiting Program. Goodbye!\n");
	return 0;
}
