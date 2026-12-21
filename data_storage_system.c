#include <stdio.h>


typedef struct {
	const char *name;
	int quantity;
	const char *unit;
} Component;

typedef struct {
	const char *category_name;
	Component *components;
	int component_count;
} ComponentCategory;

int main(void){

	Component resistor_list[] = {
		{"10k Resistor", 150 , "In Stock"},
		{"1k Resistor", 100 , "In Stock"},
		{"100 Resistor", 75 , "In Stock"}
	};

	Component inductor_list[] = {
		{"100uH Inductor", 100 , "In Stock"},
		{"10uH Inductor", 10 , "In Stock"}
	};

	Component switch_list[] = {
		{"Main Power SW", 20, "In Stock"}
	};


        ComponentCategory catalog[] = {
		{"Resistors", resistor_list , 3},
		{"Inductors", inductor_list , 2},
		{"Switches", switch_list    , 1}
	};
	int catalog_size = 3;

	int running = 1;
	int choice;

	// Component Category Selection
	while (running) {
		printf("\n=========================\n");
		printf("     Component Catalog   \n");
		printf("=========================\n");
		for (int i = 0; i < catalog_size; i++){
			printf("[%d] %s\n", i + 1, catalog[i].category_name);
		}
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

		int cat_idx = choice - 1;
		if (cat_idx < 0 || cat_idx >= catalog_size) {
			printf("Invalid Category Selection... Try Again\n");
			continue;
		}

		ComponentCategory *selected_cat = &catalog[cat_idx];

	// Sub Menu, Finding specific value
	//
	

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
	printf("Exiting Program. Goodbye!\n");
	return 0;
}


