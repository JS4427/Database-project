#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct component {
	struct component *next;
	const char *name;
	int quantity;
	const char *unit;
} Component;

typedef struct category {
	struct category *next;
	char *category_name;
	Component *components;
} ComponentCategory;

ComponentCategory *catalog = NULL;

int add_category(char *name, Component *components)
{
	ComponentCategory *new;

	new = malloc(sizeof(ComponentCategory));
	if (new == NULL) exit(10);

	new->category_name = name;
	new->components     = components;

	new->next          = catalog;
	catalog            = new;

	return 0;
}

ComponentCategory *getcategory(char *name) 
{
	
	ComponentCategory *catt;	
	
	for (catt = catalog; catt; catt = catt->next) {
		if (strcmp(name, catt->category_name) == 0) {
			return catt;
		}
	}
	return NULL;
}

int add_component(ComponentCategory *catt, const char *name, int quantity, const char *unit)
{
	Component *new;

	new = malloc(sizeof(Component));
	if (new == NULL) exit(10);

	new->name 	 = name;
	new->quantity    = quantity;
	new->unit	 = unit;

	new->next        = catt->components;
	catt->components = new;
	
	return 0;

}

#define DB_FILE "database.db"

void save_database(void)
{
	FILE *f;
	ComponentCategory *cc;
	Component *cm;
	
	f = fopen(DB_FILE, "w");
	if (f == NULL){
		printf("Failed to open database for writing!\n");
		exit(1);
	}

	cc = catalog;
	while (cc) {
		cm = cc->components;
		while (cm) {
			fprintf(f, "%s,%s,%d,%s\n", cc->category_name, cm->name, cm->quantity, cm->unit);
			cm = cm->next;
		}
		cc = cc->next;
	}
	fclose(f);	
}

void read_database(void)
{
	FILE *f;
	char buffer[255];
	char *ct_name;
	char *cm_name;
	char *quantity;
	char *unit;
	char *ptr;
	ComponentCategory *catt;

	f = fopen(DB_FILE, "r");
	if (f == NULL){
		printf("Failed to open database for reading\n");
		exit(1);
	}
	while (!feof(f)) {
		buffer[0] = 0;
		fgets(buffer, sizeof(buffer) - 1, f);
		if (buffer[0] == 0)
			continue;
		buffer[strlen(buffer) - 1] = '\0';
	//	printf("%s\n", buffer);

		ct_name = buffer;
		ptr = strchr(ct_name, ',');
		*ptr = 0;
	//	printf("%s\n", ct_name);
		
		cm_name = ptr + 1;
		ptr = strchr(cm_name, ',');
		*ptr = 0;
	//	printf("%s\n", cm_name);

		quantity = ptr + 1;
		ptr = strchr(quantity, ',');
		*ptr = 0;
	//	printf("%s\n", quantity);

		unit = ptr + 1;
	//	printf("%s\n\n", unit);

		catt = getcategory(ct_name);
		if (catt == NULL) {
			add_category(strdup(ct_name), NULL);
		}

		add_component(getcategory(ct_name), cm_name, strtol(quantity, NULL, 10), unit);
	}
	
}
int main(void){
							// Change to allow resistor, and inductor etc... to be dynamically scaled arrays :D


	Component custom_one[45]   = {{NULL, 0, 0}};
	Component custom_two[45]   = {{NULL, 0, 0}};
	Component custom_three[45] = {{NULL, 0, 0}};
	int custom_buffers_used = 0;

	ComponentCategory *catalog = NULL;
	int running = 1;
	int choice;

	read_database();
#if 0	
	Component *list = NULL;

	list = add_component(list, "10K Resistor", 150, "Ohms");
	list = add_component(list, "1K Resistor", 100, "Ohms");
	list = add_component(list, "100 Resistor", 75, "Ohms");
	add_category("Resistors", list);
	
	list = NULL;
	list = add_component(list, "100uH Inductor", 100, "Henries");
	list = add_component(list, "10uH Inductor", 10, "Henries");
	add_category("Inductors", list);


	list = NULL;
	list = add_component(list, "Switch", 20, "In Stock");
	add_category("Switches", list);

#endif
	

	// Component Category Selection
#if 0 
	while (running) {
		printf("\n=========================\n");
		printf("     Component Catalog   \n");
		printf("=========================\n");
		printf("[1] Add a new component or category\n");
		printf("[2] Modify an existing category\n");
		printf("[0] Exit Program\n");
		printf("Please select a category number: ");

		if (scanf("%d", &choice) != 1) {
			printf("Invalid Input, please enter a number.\n");
			while(getchar() != '\n');
			continue;
		}

		if (choice == 0) {
			running = false;
			break;
		}
		
		// Scan through the categories, and count :D
		int cat_count = 0;
		while (catalog[cat_count].category_name[0] != '\0') {
			cat_count++;
		}

		//Path 1, adding a new component or category
		//

		if (choice == 1) {
			printf("\n==== Add Menu ====\n");
			for (int i = 0; i < cat_count; i++){
				printf("[%d] Add to existing category: %s\n", i + 1, catalog[i].category_name);
			}
			printf("[%d] Create a BRAND NEW category\n", cat_count + 1);
			printf("[0] Back to main menu\n");
			printf("Select Option: \n");

			int add_choice;
			if (scanf("%d", &add_choice) != 1){
				printf("Invalid Input.\n");
				while(getchar() != '\n');
				continue;
			}

			if (add_choice == 0) continue;

			ComponentCategory *target_cat = NULL;

			//Add a new category
			

	else if (choice == 2) {
		printf("\nSelect Category to Modify:\n");
		for (int i = 0; i < cat_count; i++){
			printf("[%d] %s\n", i+1, catalog[i].category_name);
		}
		printf("[0] return to main menu\n");
		printf("Select Category Number: ");

		int cat_choice;
		if(scanf("%d", &cat_choice) != 1) {
			printf("Invalid input...\n");
			while(getchar() != '\n');
			continue;
		}

		if (cat_choice == 0) continue;
		int cat_idx = cat_choice - 1;

		if (cat_idx < 0 || cat_idx >= cat_count){
			printf("Invalid Category Selection\n");
			continue;
		}

		ComponentCategory *selected_cat = &catalog[cat_idx];

	int in_category = 1;
	while (in_category) {
		printf("\n--- %s ---\n", selected_cat->category_name);
		for (int i = 0; i < selected_cat->component_count; i++) {
			Component *c = &selected_cat->components[i];
			printf("[%d] %s -> Quantity: %d %s\n",
					i + 1, c->name, c->quantity, c->unit);
		}
		printf("[0] Back to Categories\n");
		printf("Select a Component Number: ");

		if (scanf("%d", &choice) != 1) {
			printf("Invalid Input.\n");
			while(getchar() != '\n');
			continue;
		}

		if (choice == 0) {
			in_category = false; // Exits Sub-Menu
			break;
		}

		int comp_idx = choice - 1;
		if (comp_idx < 0 || comp_idx >= selected_cat->component_count) {
			printf("Invalid Component Selection... Try Again.\n");
			continue;
		}

		Component *selected_comp = &selected_cat->components[comp_idx];

		// Value Input / Modification
		//

		int new_qty;
		printf("\nModifying [%s]\n", selected_comp->name);
		printf("Enter new quantity (%s): ", selected_comp->unit);

		if (scanf("%d", &new_qty) == 1) {
			selected_comp->quantity = new_qty;
			printf("Successfully updated to %d %s!\n", new_qty, selected_comp->unit);
		} else {
			printf("Invalid Value Entered.\n");
			while(getchar() != '\n');
		}
	  }
     }
#endif	
	printf("Exiting Program. Goodbye!\n");
	return 0;
}


