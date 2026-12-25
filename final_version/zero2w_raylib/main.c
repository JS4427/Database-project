#include "raylib.h"
#include "storage_core.h"
#include "led_driver.h"

#include <ctype.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile sig_atomic_t g_stop_requested = 0;

static void handle_stop_signal(int sig)
{
	(void)sig;
	g_stop_requested = 1;
}

#ifndef PI
#define PI 3.14159265358979323846f
#endif

/* DrawRectangleRoundedLines dropped lineThick in raylib 5.5 */
static inline void draw_rounded_border(Rectangle rec, float rnd, int seg, Color col)
{
#if defined(RAYLIB_VERSION_MAJOR) && \
    (RAYLIB_VERSION_MAJOR > 5 || (RAYLIB_VERSION_MAJOR == 5 && RAYLIB_VERSION_MINOR >= 5))
	DrawRectangleRoundedLines(rec, rnd, seg, col);
#else
	DrawRectangleRoundedLines(rec, rnd, seg, 1.5f, col);
#endif
}

/* ---- Blue & Black Color Scale Palette ---- */
#define COL_BG_3D        ((Color){   4,   7,  14, 255 })
#define COL_BG_PANEL     ((Color){   7,  12,  22, 255 })
#define COL_BG_CARD      ((Color){  12,  21,  38, 255 })
#define COL_BTN_IDLE     ((Color){  16,  30,  54, 255 })
#define COL_BTN_ALT      ((Color){  20,  40,  72, 255 })
#define COL_BTN_ACTIVE   ((Color){  34, 138, 245, 255 })
#define COL_BORDER_DIM   ((Color){  26,  54,  96, 255 })
#define COL_BORDER_HI    ((Color){  72, 168, 255, 255 })
#define COL_TXT_BRIGHT   ((Color){ 214, 236, 255, 255 })
#define COL_TXT_ACCENT   ((Color){  92, 186, 255, 255 })
#define COL_TXT_MUTED    ((Color){  96, 132, 174, 255 })
#define COL_TXT_ON_ACT   ((Color){   4,  10,  20, 255 })

#define DEFAULT_SCREEN_W 960
#define DEFAULT_SCREEN_H 540
#define LEFT_INDEX_W 216
#define RIGHT_PANEL_W 246
#define DEFAULT_SLEEP_TIMEOUT_SEC 60.0f

/* Zoom distance bounds (smaller cam_dist = larger cube on screen) */
#define CAM_DIST_MIN 4.2f
#define CAM_DIST_DEFAULT 8.4f
#define CAM_DIST_MAX 14.5f
#define CAM_ZOOM_STEP 0.85f

/* 3D cabinet geometry constants (world units) */
#define CELL_PITCH_X 1.45f
#define CELL_PITCH_Y 1.15f
#define CELL_PITCH_Z 1.45f
#define BIN_W 1.12f
#define BIN_H 0.72f
#define BIN_D 1.12f

typedef enum {
	TAB_CONTROLS = 0,
	TAB_SEARCH = 1,
	TAB_ALERTS = 2,
	TAB_BROWSE = 3
} PanelTab;

typedef struct {
	int col;   /* 1..3 */
	int row;   /* 1..3 (r1=back, r3=front) */
	int layer; /* 1..3 (L1=bot, L3=top) */
	int sub;   /* 1..sub_count */
	BoundingBox box;
	Vector3 center;
	Vector3 size;
} SlotGeometry;

typedef struct {
	StorageDB db;
	LedController leds;

	/* Camera orbit & zoom */
	float cam_yaw;
	float cam_pitch;
	float cam_dist;
	Vector3 cam_target;

	/* Pointer / capacitive touch drag state */
	bool pointer_down_in_3d;
	bool pointer_dragged;
	Vector2 pointer_start;
	Vector2 pointer_last;

	/* Active selection */
	int sel_col;
	int sel_row;
	int sel_layer;
	int sel_sub;

	/* Layer filter: 0 = All, 1..3 = single layer */
	int layer_filter;

	/* UI & Search state */
	PanelTab active_tab;
	int browse_scroll;
	int alert_scroll;
	int search_scroll;
	char search_query[48];
	bool show_touch_kbd;

	bool move_mode;
	Component *moving_comp;

	/* Inactivity sleep mode (default 60s) */
	float sleep_timeout_sec;
	float idle_timer;
	bool sleeping;
	float sleep_fade;       /* 0.0 = awake, 1.0 = fully asleep */
	Vector2 last_activity_pos;

	float elapsed_time;
	char status_msg[128];
	float status_timer;
} AppState;

static void set_status(AppState *app, const char *msg)
{
	snprintf(app->status_msg, sizeof(app->status_msg), "%s", msg);
	app->status_timer = 4.0f;
}

static void clamp_zoom(AppState *app)
{
	if (app->cam_dist < CAM_DIST_MIN) app->cam_dist = CAM_DIST_MIN;
	if (app->cam_dist > CAM_DIST_MAX) app->cam_dist = CAM_DIST_MAX;
}

static int compute_zoom_percent(const AppState *app)
{
	return (int)lroundf((CAM_DIST_DEFAULT / app->cam_dist) * 100.0f);
}

static void search_append_char(AppState *app, char ch)
{
	size_t len = strlen(app->search_query);
	if (len + 1 < sizeof(app->search_query)) {
		app->search_query[len] = ch;
		app->search_query[len + 1] = '\0';
		app->search_scroll = 0;
	}
}

static void search_backspace(AppState *app)
{
	size_t len = strlen(app->search_query);
	if (len > 0) {
		app->search_query[len - 1] = '\0';
		app->search_scroll = 0;
	}
}

static bool is_non_value_unit(const char *unit)
{
	if (!unit || !unit[0]) return true;
	return storage_str_contains_ci(unit, "in stock") ||
	       storage_str_contains_ci(unit, "stock") ||
	       storage_str_contains_ci(unit, "pcs") ||
	       storage_str_contains_ci(unit, "piece") ||
	       storage_str_contains_ci(unit, "count") ||
	       storage_str_contains_ci(unit, "unit") ||
	       strcmp(unit, "ea") == 0;
}

static void extract_component_value(const Component *comp, char *out, size_t out_size)
{
	if (!comp || !out || out_size == 0) {
		if (out && out_size > 0) snprintf(out, out_size, "N/A");
		return;
	}

	char token[48] = { 0 };
	const char *p = comp->name;
	while (*p) {
		if (isdigit((unsigned char)*p)) {
			size_t i = 0;
			while (p[i] && !isspace((unsigned char)p[i]) && i + 1 < sizeof(token)) {
				token[i] = p[i];
				i++;
			}
			token[i] = '\0';
			break;
		}
		p++;
	}

	bool has_unit = !is_non_value_unit(comp->unit);
	if (token[0] == '\0') {
		if (has_unit) {
			snprintf(out, out_size, "%s", comp->unit);
		} else {
			snprintf(out, out_size, "N/A");
		}
		return;
	}

	bool token_has_unit_letter = false;
	size_t tlen = strlen(token);
	if (tlen > 0 && has_unit) {
		char last = (char)tolower((unsigned char)token[tlen - 1]);
		if ((last == 'h' && storage_str_contains_ci(comp->unit, "henr")) ||
		    (last == 'f' && storage_str_contains_ci(comp->unit, "farad")) ||
		    (last == 'v' && storage_str_contains_ci(comp->unit, "volt")) ||
		    (last == 'a' && storage_str_contains_ci(comp->unit, "amp")) ||
		    (last == 'w' && storage_str_contains_ci(comp->unit, "watt"))) {
			token_has_unit_letter = true;
		}
	}

	if (has_unit && !token_has_unit_letter) {
		snprintf(out, out_size, "%s %s", token, comp->unit);
	} else {
		snprintf(out, out_size, "%s", token);
	}
}

static bool component_matches_query(const ComponentCategory *cat,
                                    const Component *comp,
                                    const char *query)
{
	if (!query || query[0] == '\0') return true;
	if (!comp) return false;
	if (storage_str_contains_ci(comp->name, query)) return true;
	if (cat && storage_str_contains_ci(cat->category_name, query)) return true;
	if (storage_str_contains_ci(comp->unit, query)) return true;
	char val[64];
	extract_component_value(comp, val, sizeof(val));
	if (storage_str_contains_ci(val, query)) return true;
	return false;
}

static Vector3 cell_center_world(int col, int row, int layer)
{
	Vector3 v;
	v.x = (float)(col - 2) * CELL_PITCH_X;
	v.y = (float)(layer - 2) * CELL_PITCH_Y;
	v.z = (float)(row - 2) * CELL_PITCH_Z;
	return v;
}

static SlotGeometry build_slot_geometry(int col, int row, int layer, int sub, int sub_count)
{
	SlotGeometry g;
	g.col = col;
	g.row = row;
	g.layer = layer;
	g.sub = sub;

	Vector3 base = cell_center_world(col, row, layer);
	if (sub_count > 1) {
		float gap = 0.06f;
		float sw = (BIN_W - gap * (float)(sub_count - 1)) / (float)sub_count;
		float start_x = base.x - BIN_W * 0.5f + sw * 0.5f;
		g.center.x = start_x + (float)(sub - 1) * (sw + gap);
		g.center.y = base.y;
		g.center.z = base.z;
		g.size.x = sw;
		g.size.y = BIN_H;
		g.size.z = BIN_D;
	} else {
		g.center = base;
		g.size.x = BIN_W;
		g.size.y = BIN_H;
		g.size.z = BIN_D;
	}

	g.box.min.x = g.center.x - g.size.x * 0.5f;
	g.box.min.y = g.center.y - g.size.y * 0.5f;
	g.box.min.z = g.center.z - g.size.z * 0.5f;
	g.box.max.x = g.center.x + g.size.x * 0.5f;
	g.box.max.y = g.center.y + g.size.y * 0.5f;
	g.box.max.z = g.center.z + g.size.z * 0.5f;
	return g;
}

static Camera3D make_orbit_camera(const AppState *app)
{
	Camera3D cam;
	memset(&cam, 0, sizeof(cam));
	cam.target = app->cam_target;
	cam.up = (Vector3){ 0.0f, 1.0f, 0.0f };
	cam.fovy = 38.0f;
	cam.projection = CAMERA_PERSPECTIVE;

	float cp = cosf(app->cam_pitch);
	cam.position.x = app->cam_target.x + app->cam_dist * cp * sinf(app->cam_yaw);
	cam.position.y = app->cam_target.y + app->cam_dist * sinf(app->cam_pitch);
	cam.position.z = app->cam_target.z + app->cam_dist * cp * cosf(app->cam_yaw);
	return cam;
}

static bool ui_button(Rectangle r, const char *label, Color bg, Color fg, bool active)
{
	Vector2 mp = GetMousePosition();
	bool hover = CheckCollisionPointRec(mp, r);
	bool pressed = hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

	Color fill = bg;
	if (active) {
		fill = COL_BTN_ACTIVE;
		fg = COL_TXT_ON_ACT;
	} else if (hover) {
		fill.r = (unsigned char)((int)fill.r + 12 > 255 ? 255 : (int)fill.r + 12);
		fill.g = (unsigned char)((int)fill.g + 24 > 255 ? 255 : (int)fill.g + 24);
		fill.b = (unsigned char)((int)fill.b + 42 > 255 ? 255 : (int)fill.b + 42);
	}

	DrawRectangleRounded(r, 0.22f, 6, fill);
	draw_rounded_border(r, 0.22f, 6, active ? COL_TXT_BRIGHT : COL_BORDER_DIM);

	int font_size = (r.height < 28.0f) ? 12 : (r.height < 34.0f ? 13 : 14);
	int tw = MeasureText(label, font_size);
	int tx = (int)(r.x + (r.width - (float)tw) * 0.5f);
	int ty = (int)(r.y + (r.height - (float)font_size) * 0.5f);
	DrawText(label, tx, ty, font_size, fg);
	return pressed;
}

static Vector3 vec3_norm(Vector3 v)
{
	float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
	if (len > 1e-6f) {
		v.x /= len;
		v.y /= len;
		v.z /= len;
	}
	return v;
}

static Vector3 vec3_cross(Vector3 a, Vector3 b)
{
	return (Vector3){
		a.y * b.z - a.z * b.y,
		a.z * b.x - a.x * b.z,
		a.x * b.y - a.y * b.x
	};
}

static Ray viewport_screen_ray(Vector2 pos, Camera3D cam, Rectangle view_rect)
{
	float nx = ((pos.x - view_rect.x) / view_rect.width) * 2.0f - 1.0f;
	float ny = 1.0f - ((pos.y - view_rect.y) / view_rect.height) * 2.0f;
	float aspect = view_rect.width / view_rect.height;
	float tan_half_fov = tanf((cam.fovy * PI / 180.0f) * 0.5f);

	Vector3 forward = vec3_norm((Vector3){
		cam.target.x - cam.position.x,
		cam.target.y - cam.position.y,
		cam.target.z - cam.position.z
	});
	Vector3 right = vec3_norm(vec3_cross(forward, cam.up));
	Vector3 up = vec3_cross(right, forward);

	Vector3 dir = {
		forward.x + right.x * (nx * aspect * tan_half_fov) + up.x * (ny * tan_half_fov),
		forward.y + right.y * (nx * aspect * tan_half_fov) + up.y * (ny * tan_half_fov),
		forward.z + right.z * (nx * aspect * tan_half_fov) + up.z * (ny * tan_half_fov)
	};

	Ray ray;
	ray.position = cam.position;
	ray.direction = vec3_norm(dir);
	return ray;
}

static void select_component_in_3d(AppState *app, const Component *c)
{
	if (!c) return;
	if (storage_is_valid_coord(c->grid_col, c->grid_row, c->grid_layer)) {
		app->sel_col = c->grid_col;
		app->sel_row = c->grid_row;
		app->sel_layer = c->grid_layer;
		app->sel_sub = (c->sub_section >= 1) ? c->sub_section : 1;
		app->layer_filter = 0;
	}
}

static void handle_3d_pick(AppState *app, Camera3D cam, Vector2 screen_pos, Rectangle view_rect)
{
	Ray ray = viewport_screen_ray(screen_pos, cam, view_rect);

	float best_dist = 1e9f;
	int best_c = 0, best_r = 0, best_l = 0, best_s = 0;

	for (int l = 1; l <= GRID_LAYERS; l++) {
		if (app->layer_filter != 0 && app->layer_filter != l) {
			continue;
		}
		for (int r = 1; r <= GRID_ROWS; r++) {
			for (int c = 1; c <= GRID_COLS; c++) {
				int sub_count = app->db.grid[l - 1][r - 1][c - 1].sub_count;
				for (int s = 1; s <= sub_count; s++) {
					SlotGeometry g = build_slot_geometry(c, r, l, s, sub_count);
					RayCollision hit = GetRayCollisionBox(ray, g.box);
					if (hit.hit && hit.distance < best_dist) {
						best_dist = hit.distance;
						best_c = c;
						best_r = r;
						best_l = l;
						best_s = s;
					}
				}
			}
		}
	}

	if (best_c == 0) {
		return;
	}

	if (app->move_mode && app->moving_comp != NULL) {
		Component *target_occ = app->db.grid[best_l - 1][best_r - 1][best_c - 1].slots[best_s - 1];
		if (target_occ != NULL && target_occ != app->moving_comp) {
			set_status(app, "Slot occupied! Tap an empty slot.");
		} else if (storage_move_component(&app->db, app->moving_comp,
		                                  best_c, best_r, best_l, best_s, 0)) {
			storage_save(&app->db);
			app->sel_col = best_c;
			app->sel_row = best_r;
			app->sel_layer = best_l;
			app->sel_sub = best_s;
			app->move_mode = false;
			app->moving_comp = NULL;
			set_status(app, "Moved item & saved database.db");
		}
		return;
	}

	app->sel_col = best_c;
	app->sel_row = best_r;
	app->sel_layer = best_l;
	app->sel_sub = best_s;
}

static void draw_cabinet_3d(const AppState *app, Camera3D cam)
{
	BeginMode3D(cam);

	float frame_w = GRID_COLS * CELL_PITCH_X + 0.30f;
	float frame_h = GRID_LAYERS * CELL_PITCH_Y + 0.20f;
	float frame_d = GRID_ROWS * CELL_PITCH_Z + 0.30f;

	/* Deep cobalt outer wireframe cabinet */
	DrawCubeWires((Vector3){ 0.0f, 0.0f, 0.0f }, frame_w, frame_h, frame_d,
	              (Color){ 40, 102, 185, 220 });

	for (int l = 1; l <= GRID_LAYERS; l++) {
		if (app->layer_filter != 0 && app->layer_filter != l) {
			continue;
		}
		float shelf_y = (float)(l - 2) * CELL_PITCH_Y - BIN_H * 0.5f - 0.06f;
		Color plate = (app->sel_layer == l)
		                  ? (Color){ 16, 48, 98, 120 }
		                  : (Color){ 9, 24, 52, 85 };
		DrawCube((Vector3){ 0.0f, shelf_y, 0.0f }, frame_w - 0.1f, 0.05f, frame_d - 0.1f, plate);
		DrawCubeWires((Vector3){ 0.0f, shelf_y, 0.0f }, frame_w - 0.1f, 0.05f, frame_d - 0.1f,
		              (Color){ 32, 86, 162, 165 });
	}

	/* Pass 1: Blue-and-black shaded occupied & selected bins (flashing in electric blue for low stock) */
	for (int l = 1; l <= GRID_LAYERS; l++) {
		if (app->layer_filter != 0 && app->layer_filter != l) {
			continue;
		}
		for (int r = 1; r <= GRID_ROWS; r++) {
			for (int c = 1; c <= GRID_COLS; c++) {
				const StorageCell *cell = &app->db.grid[l - 1][r - 1][c - 1];
				for (int s = 1; s <= cell->sub_count; s++) {
					const Component *comp = cell->slots[s - 1];
					bool is_sel = (c == app->sel_col && r == app->sel_row &&
					               l == app->sel_layer && s == app->sel_sub);
					if (comp == NULL && !is_sel) {
						continue;
					}

					SlotGeometry g = build_slot_geometry(c, r, l, s, cell->sub_count);
					StockFlashPattern pat = led_controller_get_slot_pattern(&app->leds, c, r, l, s);
					float inten = led_controller_get_slot_intensity(&app->leds, c, r, l, s);
					bool is_flashing_alert = (pat == FLASH_SLOW_BLINK ||
					                          pat == FLASH_DOUBLE_PULSE ||
					                          pat == FLASH_RAPID_STROBE);

					Color fill;
					Color wire;
					if (is_flashing_alert) {
						/* Flash between midnight navy and luminous ice-blue */
						unsigned char rr = (unsigned char)(14 + (int)(120.0f * inten));
						unsigned char gg = (unsigned char)(38 + (int)(178.0f * inten));
						unsigned char bb = (unsigned char)(84 + (int)(171.0f * inten));
						fill = (Color){ rr, gg, bb, 240 };
						wire = is_sel ? COL_TXT_BRIGHT : (Color){ 120, 206, 255, 245 };
					} else if (is_sel) {
						fill = (Color){ 34, 118, 224, 240 };
						wire = (Color){ 175, 228, 255, 255 };
					} else {
						fill = (Color){ 18, 56, 118, 225 };
						wire = (Color){ 64, 148, 236, 215 };
					}

					DrawCubeV(g.center, g.size, fill);
					DrawCubeWiresV(g.center, g.size, wire);
					if (is_sel) {
						Vector3 hi_sz = { g.size.x + 0.06f, g.size.y + 0.06f, g.size.z + 0.06f };
						DrawCubeWiresV(g.center, hi_sz, (Color){ 165, 224, 255, 255 });
					}
				}
			}
		}
	}

	/* Pass 2: 45 electric-blue WS2812B LED beads flashing with each slot's stock pattern */
	for (int l = 1; l <= GRID_LAYERS; l++) {
		if (app->layer_filter != 0 && app->layer_filter != l) {
			continue;
		}
		for (int r = 1; r <= GRID_ROWS; r++) {
			for (int c = 1; c <= GRID_COLS; c++) {
				int sub_count = app->db.grid[l - 1][r - 1][c - 1].sub_count;
				for (int s = 1; s <= sub_count; s++) {
					SlotGeometry g = build_slot_geometry(c, r, l, s, sub_count);
					LedRGB rgb = led_controller_get_slot_rgb(&app->leds, c, r, l, s);
					Vector3 led_pos = {
						g.center.x,
						g.center.y - g.size.y * 0.5f - 0.01f,
						g.center.z + g.size.z * 0.5f + 0.06f
					};

					bool lit = (rgb.r > 10 || rgb.g > 16 || rgb.b > 24);
					float base_rad = (sub_count > 1) ? 0.075f : 0.10f;
					float off_rad  = (sub_count > 1) ? 0.045f : 0.058f;
					Color led_col = lit
					                    ? (Color){ rgb.r, rgb.g, rgb.b, 255 }
					                    : (Color){ 14, 28, 52, 185 };
					DrawSphere(led_pos, lit ? base_rad : off_rad, led_col);
					if (lit) {
						DrawSphere(led_pos, base_rad * 1.6f, (Color){ rgb.r, rgb.g, rgb.b, 78 });
					}
				}
			}
		}
	}

	/* Pass 3: subtle deep-blue translucent empty slots */
	for (int l = 1; l <= GRID_LAYERS; l++) {
		if (app->layer_filter != 0 && app->layer_filter != l) {
			continue;
		}
		for (int r = 1; r <= GRID_ROWS; r++) {
			for (int c = 1; c <= GRID_COLS; c++) {
				const StorageCell *cell = &app->db.grid[l - 1][r - 1][c - 1];
				for (int s = 1; s <= cell->sub_count; s++) {
					const Component *comp = cell->slots[s - 1];
					bool is_sel = (c == app->sel_col && r == app->sel_row &&
					               l == app->sel_layer && s == app->sel_sub);
					if (comp != NULL || is_sel) {
						continue;
					}

					SlotGeometry g = build_slot_geometry(c, r, l, s, cell->sub_count);
					Color fill = (Color){ 20, 56, 114, 24 };
					Color wire = (Color){ 32, 82, 152, 92 };
					DrawCubeV(g.center, g.size, fill);
					DrawCubeWiresV(g.center, g.size, wire);
				}
			}
		}
	}

	EndMode3D();
}

static void draw_left_index_panel(AppState *app, Rectangle panel)
{
	DrawRectangleRec(panel, COL_BG_PANEL);
	DrawLine((int)(panel.x + panel.width), 0,
	         (int)(panel.x + panel.width), (int)panel.height, COL_BORDER_DIM);

	float pad = 10.0f;
	float px = panel.x + pad;
	float pw = panel.width - pad * 2.0f;
	float y = 12.0f;

	StorageCell *cell = &app->db.grid[app->sel_layer - 1][app->sel_row - 1][app->sel_col - 1];
	if (app->sel_sub < 1 || app->sel_sub > cell->sub_count) {
		app->sel_sub = 1;
	}
	Component *comp = cell->slots[app->sel_sub - 1];
	const ComponentCategory *cat = storage_find_category_of(&app->db, comp);
	int led_idx = led_slot_index(&app->leds.cfg, app->sel_col, app->sel_row,
	                             app->sel_layer, app->sel_sub);
	StockFlashPattern pat = led_controller_get_slot_pattern(&app->leds, app->sel_col,
	                                                        app->sel_row, app->sel_layer,
	                                                        app->sel_sub);
	float inten = led_controller_get_slot_intensity(&app->leds, app->sel_col,
	                                                app->sel_row, app->sel_layer,
	                                                app->sel_sub);

	DrawText("BUCKET INDEX", (int)px, (int)y, 17, COL_TXT_ACCENT);
	y += 22.0f;

	char loc[64];
	if (cell->sub_count > 1) {
		snprintf(loc, sizeof(loc), "Bin (%d,%d,L%d %s) Sub %d/%d",
		         app->sel_col, app->sel_row, app->sel_layer,
		         storage_layer_label(app->sel_layer), app->sel_sub, cell->sub_count);
	} else {
		snprintf(loc, sizeof(loc), "Bin (%d,%d,L%d %s) Single",
		         app->sel_col, app->sel_row, app->sel_layer,
		         storage_layer_label(app->sel_layer));
	}
	DrawText(loc, (int)px, (int)y, 13, COL_TXT_BRIGHT);
	y += 17.0f;

	char led_lbl[40];
	snprintf(led_lbl, sizeof(led_lbl), "Strip LED #%d / %d", led_idx, LED_SLOT_COUNT - 1);
	DrawText(led_lbl, (int)px, (int)y, 12, COL_TXT_MUTED);
	y += 20.0f;

	/* Selected Bucket Detail Card */
	Rectangle card = { px, y, pw, 192.0f };
	DrawRectangleRounded(card, 0.12f, 6, COL_BG_CARD);
	draw_rounded_border(card, 0.12f, 6, COL_BORDER_DIM);

	float cy = y + 10.0f;
	float cx = px + 10.0f;

	DrawText("COMPONENT TYPE", (int)cx, (int)cy, 11, COL_TXT_MUTED);
	cy += 14.0f;
	DrawText(cat != NULL ? cat->category_name : "Empty Bucket",
	         (int)cx, (int)cy, 16, COL_TXT_ACCENT);
	cy += 24.0f;

	DrawText("ITEM", (int)cx, (int)cy, 11, COL_TXT_MUTED);
	cy += 14.0f;
	DrawText(comp != NULL ? comp->name : "(Unassigned)",
	         (int)cx, (int)cy, 15, COL_TXT_BRIGHT);
	cy += 24.0f;

	DrawText("VALUE", (int)cx, (int)cy, 11, COL_TXT_MUTED);
	cy += 14.0f;
	char val_buf[64];
	extract_component_value(comp, val_buf, sizeof(val_buf));
	DrawText(val_buf, (int)cx, (int)cy, 15, COL_TXT_BRIGHT);
	cy += 24.0f;

	DrawText("STOCK COUNT", (int)cx, (int)cy, 11, COL_TXT_MUTED);
	cy += 14.0f;
	if (comp != NULL) {
		char qty_buf[32];
		snprintf(qty_buf, sizeof(qty_buf), "%d", comp->quantity);
		DrawText(qty_buf, (int)cx, (int)cy, 22, COL_TXT_BRIGHT);

		int low_thr = led_get_component_threshold(&app->leds.cfg, comp);
		int crit_thr = led_get_component_crit_threshold(&app->leds.cfg, comp);
		char thr_buf[48];
		snprintf(thr_buf, sizeof(thr_buf), "Low<=%d 2x<=%d", low_thr, crit_thr);
		DrawText(thr_buf, (int)cx + MeasureText(qty_buf, 22) + 8, (int)cy + 7,
		         11, COL_TXT_MUTED);
	} else {
		DrawText("--", (int)cx, (int)cy, 20, COL_TXT_MUTED);
	}
	y += 202.0f;

	/* Live Blue Flash Pattern Indicator Box */
	Rectangle pat_box = { px, y, pw, 36.0f };
	DrawRectangleRounded(pat_box, 0.16f, 6, COL_BG_CARD);
	draw_rounded_border(pat_box, 0.16f, 6, COL_BORDER_DIM);

	Color dot_col = {
		(unsigned char)(14 + (int)(70.0f * inten)),
		(unsigned char)(32 + (int)(164.0f * inten)),
		(unsigned char)(64 + (int)(191.0f * inten)),
		255
	};
	DrawCircle((int)(px + 16), (int)(y + 18), 6.0f, dot_col);
	DrawCircleLines((int)(px + 16), (int)(y + 18), 6.5f, COL_BORDER_HI);
	DrawText(led_pattern_name(pat), (int)(px + 30), (int)(y + 11), 13, COL_TXT_BRIGHT);
	y += 44.0f;

	/* Column-1 Sub-section quick summary */
	if (cell->sub_count > 1 && y + 78.0f < panel.height - 96.0f) {
		DrawText("DRAWER SUB-SECTIONS", (int)px, (int)y, 11, COL_TXT_MUTED);
		y += 15.0f;
		for (int s = 1; s <= cell->sub_count; s++) {
			Component *sc = cell->slots[s - 1];
			char row_lbl[48];
			if (sc != NULL) {
				snprintf(row_lbl, sizeof(row_lbl), "S%d: %.11s (%d)", s, sc->name, sc->quantity);
			} else {
				snprintf(row_lbl, sizeof(row_lbl), "S%d: (empty)", s);
			}
			Rectangle sr = { px, y, pw, 22.0f };
			if (ui_button(sr, row_lbl, COL_BTN_IDLE, COL_TXT_BRIGHT, app->sel_sub == s)) {
				app->sel_sub = s;
			}
			y += 25.0f;
		}
	}

	/* Flash Pattern Legend pinned to bottom */
	float ly = panel.height - 94.0f;
	DrawLine((int)px, (int)ly - 6, (int)(px + pw), (int)ly - 6, COL_BORDER_DIM);
	DrawText("BLUE LED FLASH KEY", (int)px, (int)ly, 11, COL_TXT_ACCENT);
	DrawText("Solid       : Stock OK", (int)px, (int)ly + 16, 12, COL_TXT_BRIGHT);
	DrawText("Slow Blink  : <= Low", (int)px, (int)ly + 32, 12, COL_TXT_BRIGHT);
	DrawText("2x Flash    : <= Crit", (int)px, (int)ly + 48, 12, COL_TXT_BRIGHT);
	DrawText("Rapid Flash : Out (0)", (int)px, (int)ly + 64, 12, COL_TXT_BRIGHT);
}

/* On-screen blue-and-black touch keyboard overlay for Search on Raspberry Pi touchscreen */
static Rectangle touch_keyboard_rect(Rectangle view_rect)
{
	float kh = 166.0f;
	return (Rectangle){ view_rect.x + 8.0f, view_rect.height - kh - 50.0f,
	                    view_rect.width - 16.0f, kh };
}

static void draw_touch_keyboard_overlay(AppState *app, Rectangle view_rect)
{
	if (!app->show_touch_kbd || app->active_tab != TAB_SEARCH) {
		return;
	}

	Rectangle kb = touch_keyboard_rect(view_rect);
	DrawRectangleRounded(kb, 0.08f, 6, (Color){ 6, 11, 22, 246 });
	draw_rounded_border(kb, 0.08f, 6, COL_BORDER_HI);

	static const char *rows[4] = {
		"1234567890",
		"QWERTYUIOP",
		"ASDFGHJKL",
		"ZXCVBNM"
	};

	float pad = 6.0f;
	float row_h = 31.0f;
	float gap = 4.0f;
	float y = kb.y + pad;

	for (int r = 0; r < 4; r++) {
		int len = (int)strlen(rows[r]);
		int extra_cols = (r == 3) ? 3 : 0; /* Bksp, Clr, Done on last row */
		int cols = len + extra_cols;
		float kw = (kb.width - pad * 2.0f - gap * (float)(cols - 1)) / (float)cols;
		float x = kb.x + pad;

		for (int i = 0; i < len; i++) {
			char lbl[2] = { rows[r][i], '\0' };
			Rectangle kr = { x, y, kw, row_h };
			if (ui_button(kr, lbl, COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
				search_append_char(app, rows[r][i]);
			}
			x += kw + gap;
		}

		if (r == 3) {
			if (ui_button((Rectangle){ x, y, kw, row_h }, "DEL", COL_BTN_ALT, COL_TXT_BRIGHT, false)) {
				search_backspace(app);
			}
			x += kw + gap;
			if (ui_button((Rectangle){ x, y, kw, row_h }, "CLR", COL_BTN_ALT, COL_TXT_BRIGHT, false)) {
				app->search_query[0] = '\0';
				app->search_scroll = 0;
			}
			x += kw + gap;
			if (ui_button((Rectangle){ x, y, kw, row_h }, "OK", COL_BTN_ACTIVE, COL_TXT_ON_ACT, true)) {
				app->show_touch_kbd = false;
			}
		}
		y += row_h + gap;
	}

	/* Spacebar strip at bottom of keyboard */
	float sp_w = kb.width * 0.52f;
	if (ui_button((Rectangle){ kb.x + (kb.width - sp_w) * 0.5f, y, sp_w, 22.0f },
	              "SPACE", COL_BTN_ALT, COL_TXT_BRIGHT, false)) {
		search_append_char(app, ' ');
	}
}

static void draw_viewport_hud(AppState *app, Rectangle view_rect)
{
	int bins_used = 0, slots_used = 0, slots_total = 0;
	storage_count_usage(&app->db, &bins_used, &slots_used, &slots_total);
	int low_count = led_count_low_stock_items(&app->leds.cfg, &app->db);

	DrawText("3D Storage Cabinet", (int)view_rect.x + 12, 10, 17, COL_TXT_BRIGHT);

	char stats[128];
	snprintf(stats, sizeof(stats), "Slots: %d/%d | LEDs: %s | Low: %d",
	         slots_used, slots_total,
	         app->leds.hardware_active ? "LIVE GPIO10" : "SIM",
	         low_count);
	DrawText(stats, (int)view_rect.x + 12, 30, 12, COL_TXT_MUTED);

	/* Top-right Zoom Controls: [-] [100%] [+] */
	float zx = view_rect.x + view_rect.width - 134.0f;
	float zy = 10.0f;
	if (ui_button((Rectangle){ zx, zy, 34.0f, 32.0f }, "-", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
		app->cam_dist += CAM_ZOOM_STEP;
		clamp_zoom(app);
	}
	char zbuf[16];
	snprintf(zbuf, sizeof(zbuf), "%d%%", compute_zoom_percent(app));
	if (ui_button((Rectangle){ zx + 38.0f, zy, 50.0f, 32.0f }, zbuf,
	              COL_BG_CARD, COL_TXT_ACCENT, false)) {
		app->cam_dist = CAM_DIST_DEFAULT;
	}
	if (ui_button((Rectangle){ zx + 92.0f, zy, 34.0f, 32.0f }, "+", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
		app->cam_dist -= CAM_ZOOM_STEP;
		clamp_zoom(app);
	}

	if (app->leds.test_mode) {
		Rectangle banner = { view_rect.x + 12, 50, view_rect.width - 24, 26 };
		DrawRectangleRounded(banner, 0.2f, 4, COL_BTN_ALT);
		draw_rounded_border(banner, 0.2f, 4, COL_BORDER_HI);
		char tbuf[96];
		snprintf(tbuf, sizeof(tbuf), "LED WIRING TEST: Slot strip #%d / %d",
		         app->leds.test_index, LED_SLOT_COUNT - 1);
		DrawText(tbuf, (int)banner.x + 10, (int)banner.y + 6, 13, COL_TXT_BRIGHT);
	} else if (app->move_mode && app->moving_comp != NULL) {
		Rectangle banner = { view_rect.x + 12, 50, view_rect.width - 24, 26 };
		DrawRectangleRounded(banner, 0.2f, 4, COL_BTN_ALT);
		draw_rounded_border(banner, 0.2f, 4, COL_BORDER_HI);
		char mtxt[96];
		snprintf(mtxt, sizeof(mtxt), "MOVE MODE: Tap an empty 3D slot for '%s'",
		         app->moving_comp->name);
		DrawText(mtxt, (int)banner.x + 10, (int)banner.y + 6, 13, COL_TXT_BRIGHT);
	}

	draw_touch_keyboard_overlay(app, view_rect);

	/* Bottom touch toolbar inside 3D viewport */
	float by = view_rect.height - 44.0f;
	float bx = view_rect.x + 10.0f;

	const char *layer_names[4] = { "All", "L1", "L2", "L3" };
	for (int i = 0; i < 4; i++) {
		Rectangle r = { bx + (float)i * 42.0f, by, 38.0f, 34.0f };
		if (ui_button(r, layer_names[i], COL_BTN_IDLE, COL_TXT_BRIGHT, app->layer_filter == i)) {
			app->layer_filter = i;
		}
	}

	float rx = view_rect.x + view_rect.width - 158.0f;
	if (ui_button((Rectangle){ rx, by, 50.0f, 34.0f }, "Front", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
		app->cam_yaw = 0.0f;
		app->cam_pitch = 0.22f;
	}
	if (ui_button((Rectangle){ rx + 54.0f, by, 46.0f, 34.0f }, "Iso", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
		app->cam_yaw = 0.62f;
		app->cam_pitch = 0.42f;
	}
	if (ui_button((Rectangle){ rx + 104.0f, by, 46.0f, 34.0f }, "Top", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
		app->cam_yaw = 0.0f;
		app->cam_pitch = 1.25f;
	}
}

static void draw_threshold_row(float px, float y, float pw,
                               const char *title, int cur_val,
                               int *out_delta)
{
	*out_delta = 0;
	char lbl[48];
	snprintf(lbl, sizeof(lbl), "%s <= %d", title, cur_val);
	DrawText(lbl, (int)px, (int)y, 12, COL_TXT_ACCENT);

	float by = y + 16.0f;
	float bw = (pw - 12.0f) / 4.0f;
	const int deltas[4] = { -5, -1, +1, +5 };
	const char *dlbls[4] = { "-5", "-1", "+1", "+5" };
	for (int i = 0; i < 4; i++) {
		Rectangle br = { px + (float)i * (bw + 4.0f), by, bw, 28.0f };
		if (ui_button(br, dlbls[i], COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
			*out_delta = deltas[i];
		}
	}
}

static void draw_right_controls_panel(AppState *app, Rectangle panel)
{
	DrawRectangleRec(panel, COL_BG_PANEL);
	DrawLine((int)panel.x, 0, (int)panel.x, (int)panel.height, COL_BORDER_DIM);

	float pad = 10.0f;
	float px = panel.x + pad;
	float pw = panel.width - pad * 2.0f;

	int low_count = led_count_low_stock_items(&app->leds.cfg, &app->db);
	char alert_tab_lbl[20];
	snprintf(alert_tab_lbl, sizeof(alert_tab_lbl), "Low(%d)", low_count);

	/* 4 top tabs: Edit | Find | Low(N) | All */
	float gap = 4.0f;
	float w_edit = 48.0f;
	float w_find = 50.0f;
	float w_all  = 42.0f;
	float w_low  = pw - w_edit - w_find - w_all - gap * 3.0f;

	float tx = px;
	if (ui_button((Rectangle){ tx, 10.0f, w_edit, 34.0f }, "Edit",
	              COL_BTN_IDLE, COL_TXT_BRIGHT, app->active_tab == TAB_CONTROLS)) {
		app->active_tab = TAB_CONTROLS;
		app->show_touch_kbd = false;
	}
	tx += w_edit + gap;
	if (ui_button((Rectangle){ tx, 10.0f, w_find, 34.0f }, "Find",
	              COL_BTN_IDLE, COL_TXT_BRIGHT, app->active_tab == TAB_SEARCH)) {
		app->active_tab = TAB_SEARCH;
	}
	tx += w_find + gap;
	if (ui_button((Rectangle){ tx, 10.0f, w_low, 34.0f }, alert_tab_lbl,
	              COL_BTN_IDLE, COL_TXT_BRIGHT, app->active_tab == TAB_ALERTS)) {
		app->active_tab = TAB_ALERTS;
		app->show_touch_kbd = false;
	}
	tx += w_low + gap;
	if (ui_button((Rectangle){ tx, 10.0f, w_all, 34.0f }, "All",
	              COL_BTN_IDLE, COL_TXT_BRIGHT, app->active_tab == TAB_BROWSE)) {
		app->active_tab = TAB_BROWSE;
		app->show_touch_kbd = false;
	}

	float y = 54.0f;

	if (app->active_tab == TAB_CONTROLS) {
		StorageCell *cell = &app->db.grid[app->sel_layer - 1][app->sel_row - 1][app->sel_col - 1];
		if (app->sel_sub < 1 || app->sel_sub > cell->sub_count) {
			app->sel_sub = 1;
		}
		Component *comp = cell->slots[app->sel_sub - 1];

		if (cell->sub_count > 1) {
			DrawText("SUB-SECTION", (int)px, (int)y, 11, COL_TXT_MUTED);
			y += 15.0f;
			float sw = (pw - 8.0f) / 3.0f;
			for (int s = 1; s <= cell->sub_count; s++) {
				Component *sc = cell->slots[s - 1];
				bool slot_low = (sc != NULL) && led_is_component_low(&app->leds.cfg, sc);
				char slbl[16];
				snprintf(slbl, sizeof(slbl), "S%d%s", s,
				         slot_low ? "!" : (sc != NULL ? "*" : ""));
				Rectangle sr = { px + (float)(s - 1) * (sw + 4.0f), y, sw, 30.0f };
				if (ui_button(sr, slbl, COL_BTN_IDLE, COL_TXT_BRIGHT, app->sel_sub == s)) {
					app->sel_sub = s;
				}
			}
			y += 38.0f;
		}

		if (comp != NULL) {
			DrawText("ADJUST STOCK COUNT", (int)px, (int)y, 11, COL_TXT_MUTED);
			y += 15.0f;

			const int deltas[4] = { -10, -1, +1, +10 };
			const char *dlbls[4] = { "-10", "-1", "+1", "+10" };
			float bw = (pw - 12.0f) / 4.0f;
			for (int i = 0; i < 4; i++) {
				Rectangle br = { px + (float)i * (bw + 4.0f), y, bw, 36.0f };
				if (ui_button(br, dlbls[i], COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
					comp->quantity += deltas[i];
					if (comp->quantity < 0) comp->quantity = 0;
					storage_save(&app->db);
					set_status(app, "Saved quantity to database.db");
				}
			}
			y += 44.0f;

			/* Per-item Low & Critical Flash Thresholds */
			bool has_ovr = led_has_component_override(&app->leds.cfg, comp);
			int low_thr = led_get_component_threshold(&app->leds.cfg, comp);
			int crit_thr = led_get_component_crit_threshold(&app->leds.cfg, comp);

			DrawText(has_ovr ? "ITEM THRESHOLDS (CUSTOM)" : "ITEM THRESHOLDS (GLOBAL)",
			         (int)px, (int)y, 11, COL_TXT_MUTED);
			y += 15.0f;

			int d_low = 0;
			draw_threshold_row(px, y, pw, "Slow Blink", low_thr, &d_low);
			if (d_low != 0) {
				led_set_component_thresholds(&app->leds.cfg, comp->name, low_thr + d_low, crit_thr);
				led_config_save(&app->leds.cfg);
				set_status(app, "Saved item Low flash threshold");
			}
			y += 50.0f;

			int d_crit = 0;
			draw_threshold_row(px, y, pw, "2x Flash", crit_thr, &d_crit);
			if (d_crit != 0) {
				led_set_component_thresholds(&app->leds.cfg, comp->name, low_thr, crit_thr + d_crit);
				led_config_save(&app->leds.cfg);
				set_status(app, "Saved item Critical flash threshold");
			}
			y += 50.0f;

			if (has_ovr) {
				if (ui_button((Rectangle){ px, y, pw, 26.0f }, "Reset Item to Global Rules",
				              COL_BG_CARD, COL_TXT_ACCENT, false)) {
					led_clear_component_override(&app->leds.cfg, comp->name);
					led_config_save(&app->leds.cfg);
					set_status(app, "Reset item to global thresholds");
				}
				y += 32.0f;
			}

			if (!app->move_mode) {
				if (ui_button((Rectangle){ px, y, pw, 34.0f }, "Move to Another Slot",
				              COL_BTN_ALT, COL_TXT_BRIGHT, false)) {
					app->move_mode = true;
					app->moving_comp = comp;
					set_status(app, "Tap an empty slot in 3D view");
				}
			} else {
				if (ui_button((Rectangle){ px, y, pw, 34.0f }, "Cancel Move",
				              COL_BTN_ACTIVE, COL_TXT_ON_ACT, true)) {
					app->move_mode = false;
					app->moving_comp = NULL;
					set_status(app, "Move cancelled");
				}
			}
		} else {
			DrawText("Select an occupied bin\nin the 3D view to edit\nstock or flash thresholds.",
			         (int)px, (int)y + 8, 13, COL_TXT_MUTED);
		}

		/* LED hardware quick controls pinned above footer */
		float led_y = panel.height - 96.0f;
		DrawLine((int)px, (int)led_y - 6, (int)(px + pw), (int)led_y - 6, COL_BORDER_DIM);
		float hw = (pw - 6.0f) * 0.5f;
		if (ui_button((Rectangle){ px, led_y, hw, 28.0f },
		              app->leds.cfg.show_ok_steady ? "OK: Solid" : "OK: Off",
		              COL_BTN_IDLE, COL_TXT_BRIGHT, app->leds.cfg.show_ok_steady)) {
			app->leds.cfg.show_ok_steady = !app->leds.cfg.show_ok_steady;
			led_config_save(&app->leds.cfg);
			set_status(app, "Updated OK LED steady state");
		}
		if (ui_button((Rectangle){ px + hw + 6.0f, led_y, hw, 28.0f },
		              app->leds.test_mode ? "Stop Test" : "LED Chase",
		              COL_BTN_IDLE, COL_TXT_BRIGHT, app->leds.test_mode)) {
			app->leds.test_mode = !app->leds.test_mode;
			set_status(app, app->leds.test_mode ? "Chasing LEDs #0..44" : "LED test stopped");
		}
		char wire_lbl[48];
		snprintf(wire_lbl, sizeof(wire_lbl), "Wire: %s",
		         app->leds.cfg.serpentine_wiring ? "Serp" : "Raster");
		if (ui_button((Rectangle){ px, led_y + 32.0f, hw, 24.0f }, wire_lbl,
		              COL_BG_CARD, COL_TXT_MUTED, false)) {
			app->leds.cfg.serpentine_wiring = !app->leds.cfg.serpentine_wiring;
			led_config_save(&app->leds.cfg);
			set_status(app, "Switched LED wiring order");
		}
		if (ui_button((Rectangle){ px + hw + 6.0f, led_y + 32.0f, hw, 24.0f }, "Sleep Now",
		              COL_BG_CARD, COL_TXT_ACCENT, false)) {
			app->leds.test_mode = false;
			app->sleeping = true;
			app->idle_timer = app->sleep_timeout_sec;
			SetTargetFPS(10);
		}
	} else if (app->active_tab == TAB_SEARCH) {
		DrawText("SEARCH COMPONENTS", (int)px, (int)y, 11, COL_TXT_ACCENT);
		y += 16.0f;

		/* Interactive search input box (tap to open on-screen touch keyboard, or type directly) */
		Rectangle sbox = { px, y, pw, 34.0f };
		DrawRectangleRounded(sbox, 0.16f, 6, COL_BG_CARD);
		draw_rounded_border(sbox, 0.16f, 6, COL_BORDER_HI);

		Vector2 mp = GetMousePosition();
		if (CheckCollisionPointRec(mp, sbox) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
			app->show_touch_kbd = !app->show_touch_kbd;
		}

		bool blink_cur = (((int)(app->elapsed_time * 2.0f)) % 2) == 0;
		if (app->search_query[0] != '\0') {
			char qdisp[56];
			snprintf(qdisp, sizeof(qdisp), "%s%s", app->search_query, blink_cur ? "_" : "");
			DrawText(qdisp, (int)sbox.x + 8, (int)sbox.y + 9, 15, COL_TXT_BRIGHT);
		} else {
			DrawText(blink_cur ? "Type or tap keys_" : "Type or tap keys",
			         (int)sbox.x + 8, (int)sbox.y + 10, 13, COL_TXT_MUTED);
		}
		y += 40.0f;

		/* Touch Keyboard toggle + Clear buttons */
		float hw = (pw - 6.0f) * 0.5f;
		if (ui_button((Rectangle){ px, y, hw + 22.0f, 30.0f },
		              app->show_touch_kbd ? "Hide Keys" : "Touch Keys",
		              COL_BTN_ALT, COL_TXT_BRIGHT, app->show_touch_kbd)) {
			app->show_touch_kbd = !app->show_touch_kbd;
		}
		if (ui_button((Rectangle){ px + hw + 28.0f, y, hw - 22.0f, 30.0f }, "Clear",
		              COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
			app->search_query[0] = '\0';
			app->search_scroll = 0;
		}
		y += 38.0f;

		/* Count & render matching components */
		int match_total = 0;
		for (ComponentCategory *cat = app->db.catalog; cat != NULL; cat = cat->next) {
			for (Component *c = cat->components; c != NULL; c = c->next) {
				if (component_matches_query(cat, c, app->search_query)) {
					match_total++;
				}
			}
		}

		char mhdr[48];
		snprintf(mhdr, sizeof(mhdr), "MATCHES: %d (tap to locate)", match_total);
		DrawText(mhdr, (int)px, (int)y, 11, COL_TXT_MUTED);
		y += 16.0f;

		const int max_visible = 6;
		if (app->search_scroll > match_total - max_visible) {
			app->search_scroll = match_total - max_visible;
		}
		if (app->search_scroll < 0) app->search_scroll = 0;

		int idx = 0;
		int drawn = 0;
		for (ComponentCategory *cat = app->db.catalog; cat != NULL; cat = cat->next) {
			for (Component *c = cat->components; c != NULL; c = c->next) {
				if (!component_matches_query(cat, c, app->search_query)) continue;
				if (idx >= app->search_scroll && drawn < max_visible) {
					bool is_sel = (c->grid_col == app->sel_col &&
					               c->grid_row == app->sel_row &&
					               c->grid_layer == app->sel_layer &&
					               c->sub_section == app->sel_sub);
					char label[64];
					snprintf(label, sizeof(label), "%.13s (%d) [%d,%d,L%d]",
					         c->name, c->quantity, c->grid_col, c->grid_row, c->grid_layer);
					if (ui_button((Rectangle){ px, y, pw, 34.0f }, label,
					              COL_BTN_IDLE, COL_TXT_BRIGHT, is_sel)) {
						select_component_in_3d(app, c);
						set_status(app, "Located component in 3D");
					}
					y += 39.0f;
					drawn++;
				}
				idx++;
			}
		}

		if (match_total == 0) {
			DrawText("No matching components.", (int)px + 4, (int)y + 10, 13, COL_TXT_MUTED);
		} else if (match_total > max_visible) {
			float nav_y = panel.height - 72.0f;
			if (ui_button((Rectangle){ px, nav_y, hw, 28.0f }, "Prev", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
				app->search_scroll -= max_visible;
				if (app->search_scroll < 0) app->search_scroll = 0;
			}
			if (ui_button((Rectangle){ px + hw + 6.0f, nav_y, hw, 28.0f }, "Next", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
				app->search_scroll += max_visible;
			}
		}
	} else if (app->active_tab == TAB_ALERTS) {
		/* Global Flash Threshold Settings */
		DrawText("GLOBAL FLASH THRESHOLDS", (int)px, (int)y, 11, COL_TXT_ACCENT);
		y += 16.0f;

		int d_glow = 0;
		draw_threshold_row(px, y, pw, "Low (Slow)", app->leds.cfg.default_threshold, &d_glow);
		if (d_glow != 0) {
			led_set_global_low_threshold(&app->leds.cfg, app->leds.cfg.default_threshold + d_glow);
			led_config_save(&app->leds.cfg);
			set_status(app, "Updated global Low threshold");
		}
		y += 50.0f;

		int d_gcrit = 0;
		draw_threshold_row(px, y, pw, "Crit (2x)", app->leds.cfg.default_crit_threshold, &d_gcrit);
		if (d_gcrit != 0) {
			led_set_global_crit_threshold(&app->leds.cfg, app->leds.cfg.default_crit_threshold + d_gcrit);
			led_config_save(&app->leds.cfg);
			set_status(app, "Updated global Critical threshold");
		}
		y += 52.0f;

		DrawLine((int)px, (int)y - 4, (int)(px + pw), (int)y - 4, COL_BORDER_DIM);
		DrawText("FLASHING LOW-STOCK SLOTS", (int)px, (int)y + 2, 11, COL_TXT_MUTED);
		y += 18.0f;

		const int max_visible = 5;
		int idx = 0;
		int drawn = 0;
		for (ComponentCategory *cat = app->db.catalog; cat != NULL; cat = cat->next) {
			for (Component *c = cat->components; c != NULL; c = c->next) {
				if (!led_is_component_low(&app->leds.cfg, c)) continue;
				if (idx >= app->alert_scroll && drawn < max_visible) {
					StockFlashPattern p = led_get_component_pattern(&app->leds.cfg, c);
					const char *tag = (p == FLASH_RAPID_STROBE) ? "[0!]" :
					                  (p == FLASH_DOUBLE_PULSE) ? "[2x]" : "[1x]";
					char label[64];
					snprintf(label, sizeof(label), "%s %.12s (%d)", tag, c->name, c->quantity);
					bool is_sel = (c->grid_col == app->sel_col &&
					               c->grid_row == app->sel_row &&
					               c->grid_layer == app->sel_layer &&
					               c->sub_section == app->sel_sub);
					if (ui_button((Rectangle){ px, y, pw, 34.0f }, label,
					              COL_BTN_IDLE, COL_TXT_BRIGHT, is_sel)) {
						select_component_in_3d(app, c);
					}
					y += 39.0f;
					drawn++;
				}
				idx++;
			}
		}

		if (idx == 0) {
			DrawText("No buckets currently flashing.", (int)px + 4, (int)y + 10, 13, COL_TXT_MUTED);
		}
	} else {
		/* Browse all components */
		const int max_visible = 8;
		int total = 0;
		for (ComponentCategory *cat = app->db.catalog; cat != NULL; cat = cat->next) {
			total += storage_count_components(cat);
		}
		if (app->browse_scroll > total - max_visible) {
			app->browse_scroll = total - max_visible;
		}
		if (app->browse_scroll < 0) {
			app->browse_scroll = 0;
		}

		int idx = 0;
		int drawn = 0;
		for (ComponentCategory *cat = app->db.catalog; cat != NULL; cat = cat->next) {
			for (Component *c = cat->components; c != NULL; c = c->next) {
				if (idx >= app->browse_scroll && drawn < max_visible) {
					bool is_sel = (c->grid_col == app->sel_col &&
					               c->grid_row == app->sel_row &&
					               c->grid_layer == app->sel_layer &&
					               c->sub_section == app->sel_sub);
					bool is_low = led_is_component_low(&app->leds.cfg, c);
					char label[64];
					snprintf(label, sizeof(label), "%s%.13s (%d)",
					         is_low ? "* " : "", c->name, c->quantity);
					if (ui_button((Rectangle){ px, y, pw, 34.0f }, label,
					              COL_BTN_IDLE, COL_TXT_BRIGHT, is_sel)) {
						select_component_in_3d(app, c);
					}
					y += 39.0f;
					drawn++;
				}
				idx++;
			}
		}

		if (total > max_visible) {
			float nav_y = panel.height - 72.0f;
			float hw = (pw - 6.0f) * 0.5f;
			if (ui_button((Rectangle){ px, nav_y, hw, 28.0f }, "Prev", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
				app->browse_scroll -= max_visible;
				if (app->browse_scroll < 0) app->browse_scroll = 0;
			}
			if (ui_button((Rectangle){ px + hw + 6.0f, nav_y, hw, 28.0f }, "Next", COL_BTN_IDLE, COL_TXT_BRIGHT, false)) {
				app->browse_scroll += max_visible;
			}
		}
	}

	/* Status footer */
	if (app->status_timer > 0.0f && app->status_msg[0] != '\0') {
		Rectangle sb = { px, panel.height - 34.0f, pw, 26.0f };
		DrawRectangleRounded(sb, 0.2f, 4, COL_BG_CARD);
		draw_rounded_border(sb, 0.2f, 4, COL_BORDER_DIM);
		DrawText(app->status_msg, (int)sb.x + 6, (int)sb.y + 6, 11, COL_TXT_ACCENT);
	}
}

static void draw_sleep_overlay(const AppState *app, int sw, int sh)
{
	if (app->sleep_fade <= 0.01f) {
		return;
	}

	unsigned char alpha = (unsigned char)(252.0f * app->sleep_fade);
	DrawRectangle(0, 0, sw, sh, (Color){ 2, 4, 8, alpha });

	if (app->sleep_fade > 0.65f) {
		float text_a = (app->sleep_fade - 0.65f) / 0.35f;
		Color title_col = { 46, 110, 190, (unsigned char)(155.0f * text_a) };
		Color sub_col   = { 38,  86, 148, (unsigned char)(125.0f * text_a) };

		const char *msg = "SLEEP MODE";
		int mw = MeasureText(msg, 22);
		DrawText(msg, (sw - mw) / 2, sh / 2 - 22, 22, title_col);

		const char *hint = "Tap screen or press any key to wake";
		int hw = MeasureText(hint, 14);
		DrawText(hint, (sw - hw) / 2, sh / 2 + 6, 14, sub_col);

		int low_count = led_count_low_stock_items(&app->leds.cfg, &app->db);
		if (low_count > 0) {
			char abuf[64];
			snprintf(abuf, sizeof(abuf), "%d low-stock slot%s flashing",
			         low_count, low_count == 1 ? "" : "s");
			int aw = MeasureText(abuf, 13);
			float pulse = 0.55f + 0.45f * sinf(app->elapsed_time * 3.0f);
			Color alert_col = { 62, 152, 245, (unsigned char)(160.0f * text_a * pulse) };
			DrawText(abuf, (sw - aw) / 2, sh / 2 + 32, 13, alert_col);
		}
	}
}

int main(int argc, char **argv)
{
	const char *db_path = "../database.db";
	const char *led_cfg = "led_config.cfg";
	bool fullscreen = false;
	bool kiosk_mode = false;
	float sleep_timeout = DEFAULT_SLEEP_TIMEOUT_SEC;
	int pos_arg = 0;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--fullscreen") == 0 || strcmp(argv[i], "-f") == 0) {
			fullscreen = true;
		} else if (strcmp(argv[i], "--kiosk") == 0) {
			fullscreen = true;
			kiosk_mode = true;
		} else if (strcmp(argv[i], "--db") == 0 && i + 1 < argc) {
			db_path = argv[++i];
		} else if (strcmp(argv[i], "--led-cfg") == 0 && i + 1 < argc) {
			led_cfg = argv[++i];
		} else if (strcmp(argv[i], "--sleep-sec") == 0 && i + 1 < argc) {
			sleep_timeout = (float)atof(argv[++i]);
			if (sleep_timeout < 0.0f) sleep_timeout = 0.0f;
		} else if (argv[i][0] != '-') {
			if (pos_arg == 0) db_path = argv[i];
			else if (pos_arg == 1) led_cfg = argv[i];
			pos_arg++;
		}
	}

	signal(SIGINT, handle_stop_signal);
	signal(SIGTERM, handle_stop_signal);

	AppState app;
	memset(&app, 0, sizeof(app));
	storage_init(&app.db, db_path);
	storage_load(&app.db);
	led_controller_init(&app.leds, led_cfg);

	app.cam_yaw = 0.62f;
	app.cam_pitch = 0.42f;
	app.cam_dist = CAM_DIST_DEFAULT;
	app.cam_target = (Vector3){ 0.0f, 0.0f, 0.0f };
	app.sel_col = 1;
	app.sel_row = 1;
	app.sel_layer = 1;
	app.sel_sub = 1;
	app.layer_filter = 0;
	app.active_tab = TAB_CONTROLS;
	app.sleep_timeout_sec = sleep_timeout;

	unsigned int flags = FLAG_MSAA_4X_HINT;
	if (fullscreen) {
		flags |= FLAG_FULLSCREEN_MODE;
	} else {
		flags |= FLAG_WINDOW_RESIZABLE;
	}
	SetConfigFlags(flags);
	InitWindow(fullscreen ? 0 : DEFAULT_SCREEN_W,
	           fullscreen ? 0 : DEFAULT_SCREEN_H,
	           "3D Storage System - Pi Zero 2 W (Blue/Black + 45 Flashing LEDs)");
	SetTargetFPS(60);

	if (kiosk_mode) {
		SetExitKey(0);
		HideCursor();
	}

	app.last_activity_pos = GetMousePosition();

	int rt_w = 0;
	int rt_h = 0;
	RenderTexture2D view_rt;
	memset(&view_rt, 0, sizeof(view_rt));

	while (!WindowShouldClose() && !g_stop_requested) {
		float dt = GetFrameTime();
		if (dt > 0.25f) dt = 0.25f;
		app.elapsed_time += dt;
		if (app.status_timer > 0.0f) {
			app.status_timer -= dt;
		}

		Vector2 mp = GetMousePosition();
		float wheel = GetMouseWheelMove();
		bool mouse_moved = (fabsf(mp.x - app.last_activity_pos.x) +
		                    fabsf(mp.y - app.last_activity_pos.y)) > 4.0f;
		if (mouse_moved) {
			app.last_activity_pos = mp;
		}
		bool any_key = (GetKeyPressed() != 0);
		bool any_pointer_click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) ||
		                         IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
		bool any_activity = any_pointer_click || IsMouseButtonDown(MOUSE_BUTTON_LEFT) ||
		                    wheel != 0.0f || mouse_moved || any_key;

		/* If sleeping: any touch/click/key wakes immediately (and consumes that first tap) */
		if (app.sleeping) {
			if (any_pointer_click || wheel != 0.0f || any_key) {
				app.sleeping = false;
				app.idle_timer = 0.0f;
				app.sleep_fade = 0.0f;
				app.pointer_down_in_3d = false;
				app.last_activity_pos = mp;
				SetTargetFPS(60);
				/* Drain any queued characters from the wake key */
				while (GetCharPressed() > 0) {}
				continue;
			}

			app.sleep_fade += dt * 2.2f;
			if (app.sleep_fade > 1.0f) app.sleep_fade = 1.0f;

			led_controller_update(&app.leds, &app.db,
			                      app.sel_col, app.sel_row, app.sel_layer, app.sel_sub,
			                      app.elapsed_time, true);

			int sw = GetScreenWidth();
			int sh = GetScreenHeight();
			BeginDrawing();
			ClearBackground((Color){ 2, 4, 8, 255 });
			draw_sleep_overlay(&app, sw, sh);
			EndDrawing();
			continue;
		}

		/* Track inactivity while awake (skip sleep during LED wiring chase test) */
		if (any_activity || app.leds.test_mode) {
			app.idle_timer = 0.0f;
		} else if (app.sleep_timeout_sec > 0.0f) {
			app.idle_timer += dt;
			if (app.idle_timer >= app.sleep_timeout_sec) {
				app.sleeping = true;
				app.pointer_down_in_3d = false;
				SetTargetFPS(10);
			}
		}

		if (app.sleep_fade > 0.0f) {
			app.sleep_fade -= dt * 4.0f;
			if (app.sleep_fade < 0.0f) app.sleep_fade = 0.0f;
		}

		/* Physical keyboard handling: type into Search when Find tab is active */
		if (app.active_tab == TAB_SEARCH) {
			int ch = GetCharPressed();
			while (ch > 0) {
				if (ch >= 32 && ch <= 126) {
					search_append_char(&app, (char)ch);
					app.idle_timer = 0.0f;
				}
				ch = GetCharPressed();
			}
			if (IsKeyPressed(KEY_BACKSPACE)) {
				search_backspace(&app);
				app.idle_timer = 0.0f;
			}
		} else {
			/* Keyboard zoom shortcuts (+ / - / 0) when not typing in Search */
			if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD)) {
				app.cam_dist -= CAM_ZOOM_STEP;
				clamp_zoom(&app);
			}
			if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT)) {
				app.cam_dist += CAM_ZOOM_STEP;
				clamp_zoom(&app);
			}
			if (IsKeyPressed(KEY_ZERO) || IsKeyPressed(KEY_KP_0)) {
				app.cam_dist = CAM_DIST_DEFAULT;
			}
		}

		led_controller_update(&app.leds, &app.db,
		                      app.sel_col, app.sel_row, app.sel_layer, app.sel_sub,
		                      app.elapsed_time, false);

		int sw = GetScreenWidth();
		int sh = GetScreenHeight();
		int left_w = (sw >= 760) ? LEFT_INDEX_W : (int)((float)sw * 0.27f);
		int right_w = (sw >= 760) ? RIGHT_PANEL_W : (int)((float)sw * 0.30f);
		int vw = sw - left_w - right_w;
		if (vw < 180) vw = 180;

		Rectangle left_rect  = { 0.0f, 0.0f, (float)left_w, (float)sh };
		Rectangle view_rect  = { (float)left_w, 0.0f, (float)vw, (float)sh };
		Rectangle right_rect = { (float)(left_w + vw), 0.0f, (float)right_w, (float)sh };

		if (vw != rt_w || sh != rt_h) {
			if (rt_w > 0 && rt_h > 0) {
				UnloadRenderTexture(view_rt);
			}
			view_rt = LoadRenderTexture(vw, sh);
			rt_w = vw;
			rt_h = sh;
		}

		Camera3D cam = make_orbit_camera(&app);

		bool over_touch_kbd = (app.show_touch_kbd && app.active_tab == TAB_SEARCH &&
		                       CheckCollisionPointRec(mp, touch_keyboard_rect(view_rect)));
		bool in_3d_canvas = CheckCollisionPointRec(mp, view_rect) &&
		                    !over_touch_kbd &&
		                    mp.y > 46.0f && mp.y < view_rect.height - 50.0f;

		if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && in_3d_canvas) {
			app.pointer_down_in_3d = true;
			app.pointer_dragged = false;
			app.pointer_start = mp;
			app.pointer_last = mp;
		}

		if (app.pointer_down_in_3d && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
			float dx = mp.x - app.pointer_last.x;
			float dy = mp.y - app.pointer_last.y;
			float total_move = fabsf(mp.x - app.pointer_start.x) + fabsf(mp.y - app.pointer_start.y);
			if (total_move > 8.0f) {
				app.pointer_dragged = true;
			}
			if (app.pointer_dragged) {
				app.cam_yaw -= dx * 0.009f;
				app.cam_pitch += dy * 0.009f;
				if (app.cam_pitch > 1.38f) app.cam_pitch = 1.38f;
				if (app.cam_pitch < -0.55f) app.cam_pitch = -0.55f;
			}
			app.pointer_last = mp;
		}

		if (app.pointer_down_in_3d && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
			if (!app.pointer_dragged) {
				handle_3d_pick(&app, cam, mp, view_rect);
			}
			app.pointer_down_in_3d = false;
		}

		if (wheel != 0.0f && CheckCollisionPointRec(mp, view_rect) && !over_touch_kbd) {
			app.cam_dist -= wheel * 0.55f;
			clamp_zoom(&app);
		}

		BeginTextureMode(view_rt);
		ClearBackground(COL_BG_3D);
		draw_cabinet_3d(&app, cam);
		EndTextureMode();

		BeginDrawing();
		ClearBackground(COL_BG_3D);

		DrawTextureRec(view_rt.texture,
		               (Rectangle){ 0.0f, 0.0f, (float)rt_w, -(float)rt_h },
		               (Vector2){ view_rect.x, 0.0f }, WHITE);

		draw_left_index_panel(&app, left_rect);
		draw_viewport_hud(&app, view_rect);
		draw_right_controls_panel(&app, right_rect);
		draw_sleep_overlay(&app, sw, sh);
		EndDrawing();
	}

	if (rt_w > 0 && rt_h > 0) {
		UnloadRenderTexture(view_rt);
	}
	CloseWindow();
	led_controller_shutdown(&app.leds);
	storage_free(&app.db);
	return 0;
}
