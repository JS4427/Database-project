#include "raylib.h"
#include "storage_core.h"
#include "led_driver.h"

#include <math.h>
#include <signal.h>
#include <stdio.h>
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

#define DEFAULT_SCREEN_W 800
#define DEFAULT_SCREEN_H 480
#define PANEL_W 320

/* 3D cabinet geometry constants (world units) */
#define CELL_PITCH_X 1.45f
#define CELL_PITCH_Y 1.15f
#define CELL_PITCH_Z 1.45f
#define BIN_W 1.12f
#define BIN_H 0.72f
#define BIN_D 1.12f

typedef enum {
	TAB_INSPECT = 0,
	TAB_ALERTS = 1,
	TAB_BROWSE = 2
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

	/* Camera orbit */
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

	/* UI state */
	PanelTab active_tab;
	int browse_scroll;
	int alert_scroll;
	bool move_mode;
	Component *moving_comp;

	float elapsed_time;
	char status_msg[128];
	float status_timer;
} AppState;

static void set_status(AppState *app, const char *msg)
{
	snprintf(app->status_msg, sizeof(app->status_msg), "%s", msg);
	app->status_timer = 4.0f;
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

static Color category_accent_color(const ComponentCategory *cat)
{
	if (cat == NULL) {
		return (Color){ 90, 185, 220, 255 };
	}
	if (storage_str_contains_ci(cat->category_name, "resistor")) {
		return (Color){ 65, 195, 235, 255 };
	}
	if (storage_str_contains_ci(cat->category_name, "inductor")) {
		return (Color){ 95, 215, 150, 255 };
	}
	if (storage_str_contains_ci(cat->category_name, "switch")) {
		return (Color){ 215, 130, 245, 255 };
	}
	return (Color){ 115, 180, 255, 255 };
}

static bool ui_button(Rectangle r, const char *label, Color bg, Color fg, bool active)
{
	Vector2 mp = GetMousePosition();
	bool hover = CheckCollisionPointRec(mp, r);
	bool pressed = hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

	Color fill = bg;
	if (active) {
		fill = (Color){ 235, 180, 45, 255 };
		fg = (Color){ 20, 22, 28, 255 };
	} else if (hover) {
		fill.r = (unsigned char)((int)fill.r + 18 > 255 ? 255 : (int)fill.r + 18);
		fill.g = (unsigned char)((int)fill.g + 18 > 255 ? 255 : (int)fill.g + 18);
		fill.b = (unsigned char)((int)fill.b + 18 > 255 ? 255 : (int)fill.b + 18);
	}

	DrawRectangleRounded(r, 0.22f, 6, fill);
	draw_rounded_border(r, 0.22f, 6, active ? RAYWHITE : (Color){ 80, 92, 112, 255 });

	int font_size = (r.height < 32.0f) ? 14 : 15;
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
			set_status(app, "Target slot is occupied! Tap an empty slot.");
		} else if (storage_move_component(&app->db, app->moving_comp,
		                                  best_c, best_r, best_l, best_s, 0)) {
			storage_save(&app->db);
			app->sel_col = best_c;
			app->sel_row = best_r;
			app->sel_layer = best_l;
			app->sel_sub = best_s;
			app->move_mode = false;
			app->moving_comp = NULL;
			set_status(app, "Moved component & saved database.db");
		}
		return;
	}

	app->sel_col = best_c;
	app->sel_row = best_r;
	app->sel_layer = best_l;
	app->sel_sub = best_s;
	app->active_tab = TAB_INSPECT;
}

static void draw_cabinet_3d(const AppState *app, Camera3D cam)
{
	BeginMode3D(cam);

	float frame_w = GRID_COLS * CELL_PITCH_X + 0.30f;
	float frame_h = GRID_LAYERS * CELL_PITCH_Y + 0.20f;
	float frame_d = GRID_ROWS * CELL_PITCH_Z + 0.30f;

	DrawCubeWires((Vector3){ 0.0f, 0.0f, 0.0f }, frame_w, frame_h, frame_d,
	              (Color){ 105, 120, 145, 220 });

	for (int l = 1; l <= GRID_LAYERS; l++) {
		if (app->layer_filter != 0 && app->layer_filter != l) {
			continue;
		}
		float shelf_y = (float)(l - 2) * CELL_PITCH_Y - BIN_H * 0.5f - 0.06f;
		Color plate = (app->sel_layer == l)
		                  ? (Color){ 65, 85, 115, 110 }
		                  : (Color){ 42, 50, 65, 80 };
		DrawCube((Vector3){ 0.0f, shelf_y, 0.0f }, frame_w - 0.1f, 0.05f, frame_d - 0.1f, plate);
		DrawCubeWires((Vector3){ 0.0f, shelf_y, 0.0f }, frame_w - 0.1f, 0.05f, frame_d - 0.1f,
		              (Color){ 90, 108, 132, 160 });
	}

	float pulse = 0.65f + 0.35f * sinf(app->elapsed_time * 4.5f);

	/* Pass 1: opaque / occupied / selected bins */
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

					bool is_low = (comp != NULL) && led_is_component_low(&app->leds.cfg, comp);
					SlotGeometry g = build_slot_geometry(c, r, l, s, cell->sub_count);
					Color fill;
					Color wire;
					if (is_sel && is_low) {
						fill = (Color){ 245, 95, 55, 248 };
						wire = (Color){ 255, 230, 90, 255 };
					} else if (is_sel) {
						fill = (Color){ 245, 195, 55, 245 };
						wire = RAYWHITE;
					} else if (is_low) {
						fill = (Color){ (unsigned char)(215.0f * pulse + 30.0f), 42, 42, 235 };
						wire = (Color){ 255, 150, 140, 255 };
					} else {
						const ComponentCategory *cat = storage_find_category_of(&app->db, comp);
						fill = category_accent_color(cat);
						fill.a = 225;
						wire = (Color){ 225, 245, 255, 220 };
					}

					DrawCubeV(g.center, g.size, fill);
					DrawCubeWiresV(g.center, g.size, wire);
				}
			}
		}
	}

	/* Pass 2: 45 individual WS2812B LED beads mounted on the front lip of every sub-section & bin */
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

					bool lit = (rgb.r > 12 || rgb.g > 12 || rgb.b > 12);
					float base_rad = (sub_count > 1) ? 0.075f : 0.10f;
					float off_rad  = (sub_count > 1) ? 0.045f : 0.058f;
					Color led_col = lit
					                    ? (Color){ rgb.r, rgb.g, rgb.b, 255 }
					                    : (Color){ 52, 58, 68, 180 };
					DrawSphere(led_pos, lit ? base_rad : off_rad, led_col);
					if (lit) {
						DrawSphere(led_pos, base_rad * 1.55f, (Color){ rgb.r, rgb.g, rgb.b, 75 });
					}
				}
			}
		}
	}

	/* Pass 3: translucent empty slots so interior items & LEDs stay clearly visible */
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
					Color fill = (cell->sub_count > 1)
					                 ? (Color){ 165, 140, 75, 36 }
					                 : (Color){ 115, 130, 155, 28 };
					Color wire = (cell->sub_count > 1)
					                 ? (Color){ 185, 155, 85, 110 }
					                 : (Color){ 95, 110, 135, 90 };
					DrawCubeV(g.center, g.size, fill);
					DrawCubeWiresV(g.center, g.size, wire);
				}
			}
		}
	}

	EndMode3D();
}

static void draw_viewport_hud(AppState *app, Rectangle view_rect)
{
	int bins_used = 0, slots_used = 0, slots_total = 0;
	storage_count_usage(&app->db, &bins_used, &slots_used, &slots_total);
	int low_count = led_count_low_stock_items(&app->leds.cfg, &app->db);

	DrawText("3D Storage Cabinet (Pi Zero 2 W)",
	         (int)view_rect.x + 12, 10, 18, RAYWHITE);

	char stats[128];
	snprintf(stats, sizeof(stats), "Slots: %d/%d | 45 LEDs: %s | Low: %d",
	         slots_used, slots_total,
	         app->leds.hardware_active ? "LIVE GPIO10" : "SIM",
	         low_count);
	DrawText(stats, (int)view_rect.x + 12, 32, 13,
	         low_count > 0 ? (Color){ 255, 145, 135, 255 } : (Color){ 165, 185, 205, 255 });

	if (app->leds.test_mode) {
		Rectangle banner = { view_rect.x + 12, 52, view_rect.width - 24, 28 };
		DrawRectangleRounded(banner, 0.2f, 4, (Color){ 32, 115, 155, 235 });
		char tbuf[96];
		snprintf(tbuf, sizeof(tbuf), "LED WIRING TEST: Lighting slot strip index #%d / %d",
		         app->leds.test_index, LED_SLOT_COUNT - 1);
		DrawText(tbuf, (int)banner.x + 10, (int)banner.y + 7, 14, RAYWHITE);
	} else if (app->move_mode && app->moving_comp != NULL) {
		Rectangle banner = { view_rect.x + 12, 52, view_rect.width - 24, 28 };
		DrawRectangleRounded(banner, 0.2f, 4, (Color){ 195, 120, 25, 235 });
		char mtxt[96];
		snprintf(mtxt, sizeof(mtxt), "MOVE MODE: Tap an empty 3D bin for '%s'",
		         app->moving_comp->name);
		DrawText(mtxt, (int)banner.x + 10, (int)banner.y + 7, 14, RAYWHITE);
	}

	/* Bottom touch toolbar inside 3D viewport */
	float by = view_rect.height - 46.0f;
	float bx = view_rect.x + 10.0f;
	Color btn_bg = (Color){ 42, 50, 66, 230 };

	const char *layer_names[4] = { "All", "L1", "L2", "L3" };
	for (int i = 0; i < 4; i++) {
		Rectangle r = { bx + (float)i * 48.0f, by, 44.0f, 36.0f };
		if (ui_button(r, layer_names[i], btn_bg, RAYWHITE, app->layer_filter == i)) {
			app->layer_filter = i;
		}
	}

	float rx = view_rect.x + view_rect.width - 184.0f;
	if (ui_button((Rectangle){ rx, by, 56.0f, 36.0f }, "Front", btn_bg, RAYWHITE, false)) {
		app->cam_yaw = 0.0f;
		app->cam_pitch = 0.22f;
		app->cam_dist = 8.4f;
	}
	if (ui_button((Rectangle){ rx + 60.0f, by, 56.0f, 36.0f }, "Iso", btn_bg, RAYWHITE, false)) {
		app->cam_yaw = 0.65f;
		app->cam_pitch = 0.44f;
		app->cam_dist = 8.6f;
	}
	if (ui_button((Rectangle){ rx + 120.0f, by, 54.0f, 36.0f }, "Top", btn_bg, RAYWHITE, false)) {
		app->cam_yaw = 0.0f;
		app->cam_pitch = 1.25f;
		app->cam_dist = 8.8f;
	}
}

static void draw_side_panel(AppState *app, Rectangle panel)
{
	DrawRectangleRec(panel, (Color){ 26, 31, 42, 255 });
	DrawLine((int)panel.x, 0, (int)panel.x, (int)panel.height, (Color){ 68, 80, 102, 255 });

	float pad = 10.0f;
	float px = panel.x + pad;
	float pw = panel.width - pad * 2.0f;
	Color btn_bg = (Color){ 46, 56, 74, 255 };

	int low_count = led_count_low_stock_items(&app->leds.cfg, &app->db);
	char alert_tab_lbl[24];
	snprintf(alert_tab_lbl, sizeof(alert_tab_lbl), "Low (%d)", low_count);

	/* 3 touch-friendly top tabs */
	float tab_w = (pw - 12.0f) / 3.0f;
	if (ui_button((Rectangle){ px, 10.0f, tab_w, 36.0f }, "Inspect",
	              btn_bg, RAYWHITE, app->active_tab == TAB_INSPECT)) {
		app->active_tab = TAB_INSPECT;
	}
	Color alert_bg = (low_count > 0) ? (Color){ 155, 42, 46, 255 } : btn_bg;
	if (ui_button((Rectangle){ px + tab_w + 6.0f, 10.0f, tab_w, 36.0f }, alert_tab_lbl,
	              alert_bg, RAYWHITE, app->active_tab == TAB_ALERTS)) {
		app->active_tab = TAB_ALERTS;
	}
	if (ui_button((Rectangle){ px + (tab_w + 6.0f) * 2.0f, 10.0f, tab_w, 36.0f }, "All",
	              btn_bg, RAYWHITE, app->active_tab == TAB_BROWSE)) {
		app->active_tab = TAB_BROWSE;
	}

	float y = 56.0f;

	if (app->active_tab == TAB_INSPECT) {
		StorageCell *cell = &app->db.grid[app->sel_layer - 1][app->sel_row - 1][app->sel_col - 1];
		if (app->sel_sub < 1 || app->sel_sub > cell->sub_count) {
			app->sel_sub = 1;
		}
		Component *comp = cell->slots[app->sel_sub - 1];
		const ComponentCategory *cat = storage_find_category_of(&app->db, comp);
		int led_idx = led_slot_index(&app->leds.cfg, app->sel_col, app->sel_row,
		                             app->sel_layer, app->sel_sub);

		char hdr[64];
		if (cell->sub_count > 1) {
			snprintf(hdr, sizeof(hdr), "(%d,%d,L%d %s) S%d  LED #%d",
			         app->sel_col, app->sel_row, app->sel_layer,
			         storage_layer_label(app->sel_layer), app->sel_sub, led_idx);
		} else {
			snprintf(hdr, sizeof(hdr), "Bin (%d,%d,L%d %s)  LED #%d",
			         app->sel_col, app->sel_row, app->sel_layer,
			         storage_layer_label(app->sel_layer), led_idx);
		}
		DrawText(hdr, (int)px, (int)y, 17, (Color){ 245, 200, 70, 255 });
		y += 24.0f;

		if (cell->sub_count > 1) {
			float sw = (pw - 12.0f) / 3.0f;
			for (int s = 1; s <= cell->sub_count; s++) {
				Component *sc = cell->slots[s - 1];
				bool slot_low = (sc != NULL) && led_is_component_low(&app->leds.cfg, sc);
				char slbl[24];
				snprintf(slbl, sizeof(slbl), "Sub %d%s", s,
				         slot_low ? "!" : (sc != NULL ? "*" : ""));
				Color sbg = slot_low ? (Color){ 145, 45, 48, 255 } : btn_bg;
				Rectangle sr = { px + (float)(s - 1) * (sw + 6.0f), y, sw, 32.0f };
				if (ui_button(sr, slbl, sbg, RAYWHITE, app->sel_sub == s)) {
					app->sel_sub = s;
				}
			}
			y += 38.0f;
		}

		/* Item info card */
		bool is_low = (comp != NULL) && led_is_component_low(&app->leds.cfg, comp);
		Rectangle card = { px, y, pw, 92.0f };
		DrawRectangleRounded(card, 0.14f, 6, (Color){ 34, 41, 56, 255 });
		draw_rounded_border(card, 0.14f, 6,
		                    is_low ? (Color){ 235, 72, 72, 255 } : (Color){ 72, 86, 110, 255 });

		if (comp != NULL) {
			DrawText(cat != NULL ? cat->category_name : "Uncategorized",
			         (int)px + 10, (int)y + 8, 13, category_accent_color(cat));
			if (is_low) {
				DrawText("LOW STOCK", (int)(px + pw - 86), (int)y + 8, 13,
				         (Color){ 255, 95, 95, 255 });
			}
			DrawText(comp->name, (int)px + 10, (int)y + 28, 19, RAYWHITE);
			char qbuf[64];
			snprintf(qbuf, sizeof(qbuf), "Stock: %d %s", comp->quantity, comp->unit);
			DrawText(qbuf, (int)px + 10, (int)y + 58, 17,
			         is_low ? (Color){ 255, 135, 120, 255 } : (Color){ 150, 235, 175, 255 });
		} else {
			DrawText("(Empty Slot)", (int)px + 12, (int)y + 34, 19,
			         (Color){ 135, 148, 168, 255 });
		}
		y += 100.0f;

		if (comp != NULL) {
			DrawText("Stock Qty:", (int)px, (int)y, 13, (Color){ 175, 190, 210, 255 });
			y += 17.0f;

			const int deltas[4] = { -10, -1, +1, +10 };
			const char *dlbls[4] = { "-10", "-1", "+1", "+10" };
			float bw = (pw - 18.0f) / 4.0f;
			for (int i = 0; i < 4; i++) {
				Rectangle br = { px + (float)i * (bw + 6.0f), y, bw, 38.0f };
				Color cbg = (deltas[i] < 0)
				                ? (Color){ 120, 52, 58, 255 }
				                : (Color){ 44, 112, 74, 255 };
				if (ui_button(br, dlbls[i], cbg, RAYWHITE, false)) {
					comp->quantity += deltas[i];
					if (comp->quantity < 0) comp->quantity = 0;
					storage_save(&app->db);
					set_status(app, "Saved quantity to database.db");
				}
			}
			y += 46.0f;

			/* Per-item low-stock LED threshold */
			int thr = led_get_component_threshold(&app->leds.cfg, comp);
			char tlbl[48];
			snprintf(tlbl, sizeof(tlbl), "LED Low Alert <= %d", thr);
			DrawText(tlbl, (int)px, (int)y + 8, 14, (Color){ 225, 185, 120, 255 });
			if (ui_button((Rectangle){ px + pw - 96.0f, y, 44.0f, 32.0f }, "-5",
			              btn_bg, RAYWHITE, false)) {
				led_set_component_threshold(&app->leds.cfg, comp->name, thr - 5);
				led_config_save(&app->leds.cfg);
				set_status(app, "Saved threshold to led_config.cfg");
			}
			if (ui_button((Rectangle){ px + pw - 46.0f, y, 44.0f, 32.0f }, "+5",
			              btn_bg, RAYWHITE, false)) {
				led_set_component_threshold(&app->leds.cfg, comp->name, thr + 5);
				led_config_save(&app->leds.cfg);
				set_status(app, "Saved threshold to led_config.cfg");
			}
			y += 40.0f;

			if (!app->move_mode) {
				if (ui_button((Rectangle){ px, y, pw, 36.0f }, "Move to Another 3D Bin",
				              (Color){ 58, 90, 140, 255 }, RAYWHITE, false)) {
					app->move_mode = true;
					app->moving_comp = comp;
					set_status(app, "Tap an empty bin in the 3D view");
				}
			} else {
				if (ui_button((Rectangle){ px, y, pw, 36.0f }, "Cancel Move",
				              (Color){ 150, 62, 62, 255 }, RAYWHITE, false)) {
					app->move_mode = false;
					app->moving_comp = NULL;
					set_status(app, "Move cancelled");
				}
			}
		}
	} else if (app->active_tab == TAB_ALERTS) {
		DrawText("Low-Stock Baskets (Red LEDs):", (int)px, (int)y, 15,
		         (Color){ 255, 145, 135, 255 });
		y += 24.0f;

		const int max_visible = 5;
		int idx = 0;
		int drawn = 0;
		for (ComponentCategory *cat = app->db.catalog; cat != NULL; cat = cat->next) {
			for (Component *c = cat->components; c != NULL; c = c->next) {
				if (!led_is_component_low(&app->leds.cfg, c)) continue;
				if (idx >= app->alert_scroll && drawn < max_visible) {
					int thr = led_get_component_threshold(&app->leds.cfg, c);
					char label[96];
					snprintf(label, sizeof(label), "%s: %d/%d [%d,%d,L%d]",
					         c->name, c->quantity, thr,
					         c->grid_col, c->grid_row, c->grid_layer);
					bool is_sel = (c->grid_col == app->sel_col &&
					               c->grid_row == app->sel_row &&
					               c->grid_layer == app->sel_layer &&
					               c->sub_section == app->sel_sub);
					if (ui_button((Rectangle){ px, y, pw, 38.0f }, label,
					              (Color){ 112, 38, 44, 255 }, RAYWHITE, is_sel)) {
						if (storage_is_valid_coord(c->grid_col, c->grid_row, c->grid_layer)) {
							app->sel_col = c->grid_col;
							app->sel_row = c->grid_row;
							app->sel_layer = c->grid_layer;
							app->sel_sub = c->sub_section;
							app->layer_filter = 0;
							app->active_tab = TAB_INSPECT;
						}
					}
					y += 44.0f;
					drawn++;
				}
				idx++;
			}
		}

		if (idx == 0) {
			DrawText("All baskets are well stocked!", (int)px + 4, (int)y + 12, 16,
			         (Color){ 135, 225, 165, 255 });
		}

		/* LED hardware control section pinned above status bar */
		float led_y = panel.height - 132.0f;
		DrawLine((int)px, (int)led_y - 6, (int)(px + pw), (int)led_y - 6,
		         (Color){ 64, 76, 98, 255 });
		DrawText("45 Slot LEDs (GPIO 10 / SPI0):", (int)px, (int)led_y, 13,
		         (Color){ 175, 195, 220, 255 });

		float hw = (pw - 8.0f) * 0.5f;
		if (ui_button((Rectangle){ px, led_y + 20.0f, hw, 34.0f },
		              app->leds.cfg.show_ok_green ? "OK Green: ON" : "OK Green: OFF",
		              btn_bg, RAYWHITE, app->leds.cfg.show_ok_green)) {
			app->leds.cfg.show_ok_green = !app->leds.cfg.show_ok_green;
			led_config_save(&app->leds.cfg);
			set_status(app, "Toggled idle green LEDs");
		}
		if (ui_button((Rectangle){ px + hw + 8.0f, led_y + 20.0f, hw, 34.0f },
		              app->leds.test_mode ? "Stop LED Test" : "LED Test Chase",
		              (Color){ 48, 86, 128, 255 }, RAYWHITE, app->leds.test_mode)) {
			app->leds.test_mode = !app->leds.test_mode;
			set_status(app, app->leds.test_mode ? "Running LED chase #0..44" : "LED test stopped");
		}

		char wire_lbl[64];
		snprintf(wire_lbl, sizeof(wire_lbl), "Wiring: %s | Bright: %d%%",
		         app->leds.cfg.serpentine_wiring ? "Serpentine" : "Raster",
		         (int)((app->leds.cfg.brightness * 100) / 255));
		if (ui_button((Rectangle){ px, led_y + 60.0f, pw, 30.0f }, wire_lbl,
		              (Color){ 36, 44, 58, 255 }, (Color){ 195, 210, 230, 255 }, false)) {
			app->leds.cfg.serpentine_wiring = !app->leds.cfg.serpentine_wiring;
			led_config_save(&app->leds.cfg);
			set_status(app, "Switched LED strip wiring order");
		}
	} else {
		/* Browse all components */
		const int max_visible = 7;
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
					char label[96];
					snprintf(label, sizeof(label), "%s%s (%d) [%d,%d,L%d]",
					         is_low ? "[!] " : "",
					         c->name, c->quantity,
					         c->grid_col, c->grid_row, c->grid_layer);
					Color rbg = is_low ? (Color){ 95, 38, 44, 255 } : (Color){ 38, 46, 62, 255 };
					if (ui_button((Rectangle){ px, y, pw, 38.0f }, label, rbg, RAYWHITE, is_sel)) {
						if (storage_is_valid_coord(c->grid_col, c->grid_row, c->grid_layer)) {
							app->sel_col = c->grid_col;
							app->sel_row = c->grid_row;
							app->sel_layer = c->grid_layer;
							app->sel_sub = c->sub_section;
							app->layer_filter = 0;
							app->active_tab = TAB_INSPECT;
						}
					}
					y += 44.0f;
					drawn++;
				}
				idx++;
			}
		}

		if (total > max_visible) {
			float nav_y = panel.height - 86.0f;
			float hw = (pw - 8.0f) * 0.5f;
			if (ui_button((Rectangle){ px, nav_y, hw, 34.0f }, "Prev", btn_bg, RAYWHITE, false)) {
				app->browse_scroll -= max_visible;
				if (app->browse_scroll < 0) app->browse_scroll = 0;
			}
			if (ui_button((Rectangle){ px + hw + 8.0f, nav_y, hw, 34.0f }, "Next", btn_bg, RAYWHITE, false)) {
				app->browse_scroll += max_visible;
			}
		}
	}

	/* Status footer */
	if (app->status_timer > 0.0f && app->status_msg[0] != '\0') {
		Rectangle sb = { px, panel.height - 38.0f, pw, 30.0f };
		DrawRectangleRounded(sb, 0.2f, 4, (Color){ 42, 62, 82, 255 });
		DrawText(app->status_msg, (int)sb.x + 8, (int)sb.y + 8, 13, (Color){ 215, 235, 255, 255 });
	}
}

int main(int argc, char **argv)
{
	const char *db_path = "../database.db";
	const char *led_cfg = "led_config.cfg";
	bool fullscreen = false;
	bool kiosk_mode = false;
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
	app.cam_dist = 8.6f;
	app.cam_target = (Vector3){ 0.0f, 0.0f, 0.0f };
	app.sel_col = 1;
	app.sel_row = 1;
	app.sel_layer = 1;
	app.sel_sub = 1;
	app.layer_filter = 0;
	app.active_tab = TAB_INSPECT;

	unsigned int flags = FLAG_MSAA_4X_HINT;
	if (fullscreen) {
		flags |= FLAG_FULLSCREEN_MODE;
	} else {
		flags |= FLAG_WINDOW_RESIZABLE;
	}
	SetConfigFlags(flags);
	InitWindow(fullscreen ? 0 : DEFAULT_SCREEN_W,
	           fullscreen ? 0 : DEFAULT_SCREEN_H,
	           "3D Storage System - Pi Zero 2 W (raylib + 45 WS2812B LEDs)");
	SetTargetFPS(60);

	if (kiosk_mode) {
		SetExitKey(0); /* Prevent accidental ESC exit in kiosk mode; SIGTERM exits cleanly */
		HideCursor();
	}

	int rt_w = 0;
	int rt_h = 0;
	RenderTexture2D view_rt;
	memset(&view_rt, 0, sizeof(view_rt));

	while (!WindowShouldClose() && !g_stop_requested) {
		float dt = GetFrameTime();
		app.elapsed_time += dt;
		if (app.status_timer > 0.0f) {
			app.status_timer -= dt;
		}

		/* Update all 45 per-slot LED states (3D preview + physical WS2812B SPI output) */
		led_controller_update(&app.leds, &app.db,
		                      app.sel_col, app.sel_row, app.sel_layer, app.sel_sub,
		                      app.elapsed_time);

		int sw = GetScreenWidth();
		int sh = GetScreenHeight();
		int panel_w = (sw >= 640) ? PANEL_W : (int)((float)sw * 0.44f);
		int vw = sw - panel_w;
		if (vw < 160) vw = 160;
		Rectangle view_rect = { 0.0f, 0.0f, (float)vw, (float)sh };
		Rectangle panel_rect = { view_rect.width, 0.0f, (float)panel_w, (float)sh };

		if (vw != rt_w || sh != rt_h) {
			if (rt_w > 0 && rt_h > 0) {
				UnloadRenderTexture(view_rt);
			}
			view_rt = LoadRenderTexture(vw, sh);
			rt_w = vw;
			rt_h = sh;
		}

		Camera3D cam = make_orbit_camera(&app);
		Vector2 mp = GetMousePosition();

		if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
		    CheckCollisionPointRec(mp, view_rect) &&
		    mp.y < view_rect.height - 52.0f) {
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

		float wheel = GetMouseWheelMove();
		if (wheel != 0.0f && CheckCollisionPointRec(mp, view_rect)) {
			app.cam_dist -= wheel * 0.5f;
			if (app.cam_dist < 5.0f) app.cam_dist = 5.0f;
			if (app.cam_dist > 14.0f) app.cam_dist = 14.0f;
		}

		BeginTextureMode(view_rt);
		ClearBackground((Color){ 18, 22, 30, 255 });
		draw_cabinet_3d(&app, cam);
		EndTextureMode();

		BeginDrawing();
		ClearBackground((Color){ 18, 22, 30, 255 });

		DrawTextureRec(view_rt.texture,
		               (Rectangle){ 0.0f, 0.0f, (float)rt_w, -(float)rt_h },
		               (Vector2){ 0.0f, 0.0f }, WHITE);

		draw_viewport_hud(&app, view_rect);
		draw_side_panel(&app, panel_rect);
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
