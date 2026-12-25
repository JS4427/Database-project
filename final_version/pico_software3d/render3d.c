#include "render3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float x, y, z; } Vec3;
typedef struct { int x, y; float z; } ProjPt;

/* Compact uppercase+digits+punctuation 5x7 font (ASCII 32..95) */
static const uint8_t FONT5X7[64][5] = {
	{0x00,0x00,0x00,0x00,0x00}, /*   */
	{0x00,0x00,0x5F,0x00,0x00}, /* ! */
	{0x00,0x07,0x00,0x07,0x00}, /* " */
	{0x14,0x7F,0x14,0x7F,0x14}, /* # */
	{0x24,0x2A,0x7F,0x2A,0x12}, /* $ */
	{0x23,0x13,0x08,0x64,0x62}, /* % */
	{0x36,0x49,0x55,0x22,0x50}, /* & */
	{0x00,0x05,0x03,0x00,0x00}, /* ' */
	{0x00,0x1C,0x22,0x41,0x00}, /* ( */
	{0x00,0x41,0x22,0x1C,0x00}, /* ) */
	{0x14,0x08,0x3E,0x08,0x14}, /* * */
	{0x08,0x08,0x3E,0x08,0x08}, /* + */
	{0x00,0x50,0x30,0x00,0x00}, /* , */
	{0x08,0x08,0x08,0x08,0x08}, /* - */
	{0x00,0x60,0x60,0x00,0x00}, /* . */
	{0x20,0x10,0x08,0x04,0x02}, /* / */
	{0x3E,0x51,0x49,0x45,0x3E}, /* 0 */
	{0x00,0x42,0x7F,0x40,0x00}, /* 1 */
	{0x42,0x61,0x51,0x49,0x46}, /* 2 */
	{0x21,0x41,0x45,0x4B,0x31}, /* 3 */
	{0x18,0x14,0x12,0x7F,0x10}, /* 4 */
	{0x27,0x45,0x45,0x45,0x39}, /* 5 */
	{0x3C,0x4A,0x49,0x49,0x30}, /* 6 */
	{0x01,0x71,0x09,0x05,0x03}, /* 7 */
	{0x36,0x49,0x49,0x49,0x36}, /* 8 */
	{0x06,0x49,0x49,0x29,0x1E}, /* 9 */
	{0x00,0x36,0x36,0x00,0x00}, /* : */
	{0x00,0x56,0x36,0x00,0x00}, /* ; */
	{0x08,0x14,0x22,0x41,0x00}, /* < */
	{0x14,0x14,0x14,0x14,0x14}, /* = */
	{0x00,0x41,0x22,0x14,0x08}, /* > */
	{0x02,0x01,0x51,0x09,0x06}, /* ? */
	{0x32,0x49,0x79,0x41,0x3E}, /* @ */
	{0x7E,0x11,0x11,0x11,0x7E}, /* A */
	{0x7F,0x49,0x49,0x49,0x36}, /* B */
	{0x3E,0x41,0x41,0x41,0x22}, /* C */
	{0x7F,0x41,0x41,0x22,0x1C}, /* D */
	{0x7F,0x49,0x49,0x49,0x41}, /* E */
	{0x7F,0x09,0x09,0x09,0x01}, /* F */
	{0x3E,0x41,0x49,0x49,0x7A}, /* G */
	{0x7F,0x08,0x08,0x08,0x7F}, /* H */
	{0x00,0x41,0x7F,0x41,0x00}, /* I */
	{0x20,0x40,0x41,0x3F,0x01}, /* J */
	{0x7F,0x08,0x14,0x22,0x41}, /* K */
	{0x7F,0x40,0x40,0x40,0x40}, /* L */
	{0x7F,0x02,0x0C,0x02,0x7F}, /* M */
	{0x7F,0x04,0x08,0x10,0x7F}, /* N */
	{0x3E,0x41,0x41,0x41,0x3E}, /* O */
	{0x7F,0x09,0x09,0x09,0x06}, /* P */
	{0x3E,0x41,0x51,0x21,0x5E}, /* Q */
	{0x7F,0x09,0x19,0x29,0x46}, /* R */
	{0x46,0x49,0x49,0x49,0x31}, /* S */
	{0x01,0x01,0x7F,0x01,0x01}, /* T */
	{0x3F,0x40,0x40,0x40,0x3F}, /* U */
	{0x1F,0x20,0x40,0x20,0x1F}, /* V */
	{0x3F,0x40,0x38,0x40,0x3F}, /* W */
	{0x63,0x14,0x08,0x14,0x63}, /* X */
	{0x07,0x08,0x70,0x08,0x07}, /* Y */
	{0x61,0x51,0x49,0x45,0x43}, /* Z */
	{0x00,0x7F,0x41,0x41,0x00}, /* [ */
	{0x02,0x04,0x08,0x10,0x20}, /* \ */
	{0x00,0x41,0x41,0x7F,0x00}, /* ] */
	{0x04,0x02,0x01,0x02,0x04}, /* ^ */
	{0x40,0x40,0x40,0x40,0x40}  /* _ */
};

void pico_ui_init(PicoUIState *ui)
{
	ui->yaw = 0.62f;
	ui->pitch = 0.42f;
	ui->dist = 7.4f;
	ui->sel_col = 1;
	ui->sel_row = 1;
	ui->sel_layer = 1;
	ui->sel_sub = 1;
	ui->layer_filter = 0;
	ui->dirty_save = 0;
}

static inline void put_px(uint16_t *fb, int x, int y, uint16_t col)
{
	if ((unsigned)x < DISP_W && (unsigned)y < DISP_H) {
		fb[y * DISP_W + x] = col;
	}
}

static void fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t col)
{
	int x0 = x < 0 ? 0 : x;
	int y0 = y < 0 ? 0 : y;
	int x1 = x + w > DISP_W ? DISP_W : x + w;
	int y1 = y + h > DISP_H ? DISP_H : y + h;
	for (int py = y0; py < y1; py++) {
		uint16_t *row = &fb[py * DISP_W];
		for (int px = x0; px < x1; px++) {
			row[px] = col;
		}
	}
}

static void draw_rect_outline(uint16_t *fb, int x, int y, int w, int h, uint16_t col)
{
	for (int px = x; px < x + w; px++) {
		put_px(fb, px, y, col);
		put_px(fb, px, y + h - 1, col);
	}
	for (int py = y; py < y + h; py++) {
		put_px(fb, x, py, col);
		put_px(fb, x + w - 1, py, col);
	}
}

static void draw_line_clipped(uint16_t *fb, int x0, int y0, int x1, int y1,
                              uint16_t col, int clip_w)
{
	int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
	int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;
	while (1) {
		if (x0 >= 0 && x0 < clip_w && y0 >= 0 && y0 < DISP_H) {
			fb[y0 * DISP_W + x0] = col;
		}
		if (x0 == x1 && y0 == y1) break;
		int e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
}

static void fill_triangle_clipped(uint16_t *fb, int x0, int y0, int x1, int y1,
                                  int x2, int y2, uint16_t col, int clip_w)
{
	if (y0 > y1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
	if (y0 > y2) { int t = x0; x0 = x2; x2 = t; t = y0; y0 = y2; y2 = t; }
	if (y1 > y2) { int t = x1; x1 = x2; x2 = t; t = y1; y1 = y2; y2 = t; }
	if (y0 == y2) return;

	for (int y = y0; y <= y2; y++) {
		if (y < 0 || y >= DISP_H) continue;
		int second_half = (y > y1) || (y1 == y0);
		int seg_h = second_half ? (y2 - y1) : (y1 - y0);
		if (seg_h == 0) continue;

		float alpha = (float)(y - y0) / (float)(y2 - y0);
		float beta  = (float)(y - (second_half ? y1 : y0)) / (float)seg_h;
		int ax = x0 + (int)((float)(x2 - x0) * alpha);
		int bx = second_half
		             ? x1 + (int)((float)(x2 - x1) * beta)
		             : x0 + (int)((float)(x1 - x0) * beta);
		if (ax > bx) { int t = ax; ax = bx; bx = t; }
		if (ax < 0) ax = 0;
		if (bx >= clip_w) bx = clip_w - 1;
		uint16_t *row = &fb[y * DISP_W];
		for (int x = ax; x <= bx; x++) {
			row[x] = col;
		}
	}
}

static void draw_text(uint16_t *fb, int x, int y, const char *s, uint16_t col)
{
	while (*s) {
		unsigned char ch = (unsigned char)*s++;
		if (ch >= 'a' && ch <= 'z') ch = (unsigned char)(ch - 'a' + 'A');
		if (ch < 32 || ch > 95) ch = '?';
		const uint8_t *glyph = FONT5X7[ch - 32];
		for (int gx = 0; gx < 5; gx++) {
			uint8_t bits = glyph[gx];
			for (int gy = 0; gy < 7; gy++) {
				if (bits & (1u << gy)) {
					put_px(fb, x + gx, y + gy, col);
				}
			}
		}
		x += 6;
	}
}

static void draw_button(uint16_t *fb, int x, int y, int w, int h,
                        const char *label, uint16_t bg, uint16_t border, uint16_t fg)
{
	fill_rect(fb, x, y, w, h, bg);
	draw_rect_outline(fb, x, y, w, h, border);
	int tw = (int)strlen(label) * 6 - 1;
	int tx = x + (w - tw) / 2;
	int ty = y + (h - 7) / 2;
	draw_text(fb, tx, ty, label, fg);
}

/* 3D projection: rotate world around Y (-yaw) then X (pitch), translate along +Z */
static Vec3 world_to_cam(Vec3 p, float yaw, float pitch, float dist)
{
	float cy = cosf(-yaw), sy = sinf(-yaw);
	float cp = cosf(pitch), sp = sinf(pitch);

	float x1 = p.x * cy - p.z * sy;
	float z1 = p.x * sy + p.z * cy;
	float y2 = p.y * cp - z1 * sp;
	float z2 = p.y * sp + z1 * cp;

	Vec3 cam;
	cam.x = x1;
	cam.y = y2;
	cam.z = dist - z2; /* camera sits at +Z looking toward origin */
	return cam;
}

static ProjPt project_point(Vec3 p, const PicoUIState *ui)
{
	Vec3 c = world_to_cam(p, ui->yaw, ui->pitch, ui->dist);
	float focal = 215.0f;
	float z = c.z < 0.5f ? 0.5f : c.z;
	ProjPt out;
	out.x = (VIEW3D_W / 2) + (int)(c.x * focal / z);
	out.y = ((DISP_H - 26) / 2 + 10) - (int)(c.y * focal / z);
	out.z = c.z;
	return out;
}

typedef struct {
	int col, row, layer, sub;
	int occupied;
	int selected;
	int is_multi;
	Vec3 center;
	Vec3 half;
	float cam_depth;
	uint8_t base_r, base_g, base_b;
} RenderBox;

static void build_box_geom(const PicoStorage *st, const PicoUIState *ui,
                           int col, int row, int layer, int sub, RenderBox *out)
{
	const float px = 1.15f, py = 0.92f, pz = 1.15f;
	const float bw = 0.88f, bh = 0.56f, bd = 0.88f;

	const PicoCell *cell = &st->grid[layer - 1][row - 1][col - 1];
	int item_idx = cell->slot_item[sub - 1];

	out->col = col;
	out->row = row;
	out->layer = layer;
	out->sub = sub;
	out->occupied = (item_idx >= 0);
	out->selected = (col == ui->sel_col && row == ui->sel_row &&
	                 layer == ui->sel_layer && sub == ui->sel_sub);
	out->is_multi = (cell->sub_count > 1);

	float bx = (float)(col - 2) * px;
	float by = (float)(layer - 2) * py;
	float bz = (float)(row - 2) * pz;

	if (cell->sub_count > 1) {
		float gap = 0.05f;
		float sw = (bw - gap * (float)(cell->sub_count - 1)) / (float)cell->sub_count;
		float sx0 = bx - bw * 0.5f + sw * 0.5f;
		out->center = (Vec3){ sx0 + (float)(sub - 1) * (sw + gap), by, bz };
		out->half = (Vec3){ sw * 0.5f, bh * 0.5f, bd * 0.5f };
	} else {
		out->center = (Vec3){ bx, by, bz };
		out->half = (Vec3){ bw * 0.5f, bh * 0.5f, bd * 0.5f };
	}

	Vec3 cc = world_to_cam(out->center, ui->yaw, ui->pitch, ui->dist);
	out->cam_depth = cc.z;

	if (out->selected) {
		out->base_r = 250; out->base_g = 200; out->base_b = 55;
	} else if (out->occupied) {
		const PicoItem *it = &st->items[item_idx];
		if (pico_str_contains_ci(it->category, "resistor")) {
			out->base_r = 65; out->base_g = 195; out->base_b = 235;
		} else if (pico_str_contains_ci(it->category, "inductor")) {
			out->base_r = 85; out->base_g = 215; out->base_b = 145;
		} else if (pico_str_contains_ci(it->category, "switch")) {
			out->base_r = 210; out->base_g = 125; out->base_b = 240;
		} else {
			out->base_r = 120; out->base_g = 180; out->base_b = 250;
		}
	} else {
		out->base_r = 65; out->base_g = 76; out->base_b = 96;
	}
}

static uint16_t shade_rgb(uint8_t r, uint8_t g, uint8_t b, float factor)
{
	int rr = (int)((float)r * factor);
	int gg = (int)((float)g * factor);
	int bb = (int)((float)b * factor);
	if (rr > 255) rr = 255;
	if (gg > 255) gg = 255;
	if (bb > 255) bb = 255;
	return rgb565((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
}

static void draw_box_3d(uint16_t *fb, const RenderBox *b, const PicoUIState *ui)
{
	float x0 = b->center.x - b->half.x, x1 = b->center.x + b->half.x;
	float y0 = b->center.y - b->half.y, y1 = b->center.y + b->half.y;
	float z0 = b->center.z - b->half.z, z1 = b->center.z + b->half.z;

	Vec3 corners[8] = {
		{x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
		{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}
	};
	ProjPt p[8];
	for (int i = 0; i < 8; i++) {
		p[i] = project_point(corners[i], ui);
	}

	/* Empty slots drawn as clean, subtle tray wireframes so occupied bins pop clearly */
	if (!b->occupied && !b->selected) {
		uint16_t wc = b->is_multi ? rgb565(92, 80, 52) : rgb565(48, 58, 76);
		if (ui->layer_filter == 0) {
			/* In ALL-layers view, draw just the bottom tray outline to avoid clutter */
			static const uint8_t base_edges[4][2] = { {0,1},{1,5},{5,4},{4,0} };
			for (int e = 0; e < 4; e++) {
				draw_line_clipped(fb, p[base_edges[e][0]].x, p[base_edges[e][0]].y,
				                  p[base_edges[e][1]].x, p[base_edges[e][1]].y, wc, VIEW3D_W);
			}
		} else {
			static const uint8_t edges[12][2] = {
				{0,1},{1,2},{2,3},{3,0},
				{4,5},{5,6},{6,7},{7,4},
				{0,4},{1,5},{2,6},{3,7}
			};
			for (int e = 0; e < 12; e++) {
				draw_line_clipped(fb, p[edges[e][0]].x, p[edges[e][0]].y,
				                  p[edges[e][1]].x, p[edges[e][1]].y, wc, VIEW3D_W);
			}
		}
		return;
	}

	/* 6 quad faces with outward CCW winding (in world coords) and directional brightness */
	static const uint8_t faces[6][4] = {
		{4, 5, 6, 7}, /* front  +Z */
		{1, 0, 3, 2}, /* back   -Z */
		{3, 7, 6, 2}, /* top    +Y */
		{0, 1, 5, 4}, /* bottom -Y */
		{5, 1, 2, 6}, /* right  +X */
		{0, 4, 7, 3}  /* left   -X */
	};
	static const float face_light[6] = { 0.88f, 0.72f, 1.00f, 0.55f, 0.76f, 0.66f };

	uint16_t edge_col = b->selected ? rgb565(255, 255, 255) : rgb565(22, 28, 38);

	for (int f = 0; f < 6; f++) {
		ProjPt a = p[faces[f][0]];
		ProjPt bb = p[faces[f][1]];
		ProjPt c = p[faces[f][2]];
		ProjPt d = p[faces[f][3]];

		/* 2D signed area back-face culling (screen Y points down) */
		int cross = (bb.x - a.x) * (c.y - a.y) - (bb.y - a.y) * (c.x - a.x);
		if (cross >= 0) continue;

		uint16_t fc = shade_rgb(b->base_r, b->base_g, b->base_b, face_light[f]);
		fill_triangle_clipped(fb, a.x, a.y, bb.x, bb.y, c.x, c.y, fc, VIEW3D_W);
		fill_triangle_clipped(fb, a.x, a.y, c.x, c.y, d.x, d.y, fc, VIEW3D_W);

		draw_line_clipped(fb, a.x, a.y, bb.x, bb.y, edge_col, VIEW3D_W);
		draw_line_clipped(fb, bb.x, bb.y, c.x, c.y, edge_col, VIEW3D_W);
		draw_line_clipped(fb, c.x, c.y, d.x, d.y, edge_col, VIEW3D_W);
		draw_line_clipped(fb, d.x, d.y, a.x, a.y, edge_col, VIEW3D_W);
	}
}

static void draw_cabinet_frame(uint16_t *fb, const PicoUIState *ui)
{
	float fx = 1.75f, fy = 1.45f, fz = 1.75f;
	Vec3 c[8] = {
		{-fx,-fy,-fz},{fx,-fy,-fz},{fx,fy,-fz},{-fx,fy,-fz},
		{-fx,-fy, fz},{fx,-fy, fz},{fx,fy, fz},{-fx,fy, fz}
	};
	ProjPt p[8];
	for (int i = 0; i < 8; i++) p[i] = project_point(c[i], ui);

	static const uint8_t edges[12][2] = {
		{0,1},{1,2},{2,3},{3,0},
		{4,5},{5,6},{6,7},{7,4},
		{0,4},{1,5},{2,6},{3,7}
	};
	uint16_t col = rgb565(92, 108, 134);
	for (int e = 0; e < 12; e++) {
		draw_line_clipped(fb, p[edges[e][0]].x, p[edges[e][0]].y,
		                  p[edges[e][1]].x, p[edges[e][1]].y, col, VIEW3D_W);
	}
}

static int cmp_box_far_to_near(const void *a, const void *b)
{
	const RenderBox *ba = (const RenderBox *)a;
	const RenderBox *bb = (const RenderBox *)b;
	if (ba->cam_depth < bb->cam_depth) return 1;
	if (ba->cam_depth > bb->cam_depth) return -1;
	return 0;
}

void pico_render_frame(uint16_t *fb, const PicoStorage *st, const PicoUIState *ui)
{
	/* Background */
	fill_rect(fb, 0, 0, VIEW3D_W, DISP_H, rgb565(18, 22, 30));
	fill_rect(fb, SIDEBAR_X, 0, SIDEBAR_W, DISP_H, rgb565(26, 32, 44));
	for (int y = 0; y < DISP_H; y++) {
		put_px(fb, SIDEBAR_X, y, rgb565(68, 82, 106));
	}

	/* Collect and sort all visible boxes back-to-front (Painter's algorithm) */
	RenderBox boxes[45];
	int count = 0;
	for (int l = 1; l <= PICO_GRID_LAYERS; l++) {
		if (ui->layer_filter != 0 && ui->layer_filter != l) continue;
		for (int r = 1; r <= PICO_GRID_ROWS; r++) {
			for (int c = 1; c <= PICO_GRID_COLS; c++) {
				int subs = st->grid[l - 1][r - 1][c - 1].sub_count;
				for (int s = 1; s <= subs; s++) {
					build_box_geom(st, ui, c, r, l, s, &boxes[count++]);
				}
			}
		}
	}
	qsort(boxes, (size_t)count, sizeof(RenderBox), cmp_box_far_to_near);

	draw_cabinet_frame(fb, ui);
	/* Pass 1: subtle empty slot guides behind solid bins */
	for (int i = 0; i < count; i++) {
		if (!boxes[i].occupied && !boxes[i].selected) {
			draw_box_3d(fb, &boxes[i], ui);
		}
	}
	/* Pass 2: solid shaded occupied & selected bins sorted back-to-front */
	for (int i = 0; i < count; i++) {
		if (boxes[i].occupied || boxes[i].selected) {
			draw_box_3d(fb, &boxes[i], ui);
		}
	}

	/* Top header inside 3D viewport */
	draw_text(fb, 6, 6, "PICO 3D STORAGE", rgb565(235, 242, 255));
	int bu = 0, su = 0, stot = 0;
	pico_storage_count_usage(st, &bu, &su, &stot);
	char ubuf[32];
	snprintf(ubuf, sizeof(ubuf), "%d/27 BINS %d/%d", bu, su, stot);
	draw_text(fb, 6, 16, ubuf, rgb565(145, 165, 195));

	/* Bottom 3D viewport touch bar: [<] [>] [ALL/L1/L2/L3] */
	int by = DISP_H - 26;
	uint16_t bbg = rgb565(42, 52, 70);
	uint16_t bbd = rgb565(88, 104, 130);
	uint16_t act_bg = rgb565(240, 185, 45);
	uint16_t white = rgb565(250, 252, 255);
	uint16_t dark = rgb565(20, 22, 28);

	draw_button(fb, 4, by, 30, 22, "<", bbg, bbd, white);
	draw_button(fb, 38, by, 30, 22, ">", bbg, bbd, white);

	const char *ltxt[4] = { "ALL", "L1", "L2", "L3" };
	for (int i = 0; i < 4; i++) {
		int active = (ui->layer_filter == i);
		draw_button(fb, 74 + i * 30, by, 28, 22, ltxt[i],
		            active ? act_bg : bbg, active ? white : bbd,
		            active ? dark : white);
	}

	/* Right sidebar inspector */
	int sx = SIDEBAR_X + 6;
	int sw = SIDEBAR_W - 12;
	char hdr[32];
	snprintf(hdr, sizeof(hdr), "BIN %d,%d L%d %s",
	         ui->sel_col, ui->sel_row, ui->sel_layer,
	         pico_layer_label(ui->sel_layer));
	draw_text(fb, sx, 8, hdr, rgb565(250, 200, 65));

	const PicoCell *cell = &st->grid[ui->sel_layer - 1][ui->sel_row - 1][ui->sel_col - 1];
	int sub = (ui->sel_sub >= 1 && ui->sel_sub <= cell->sub_count) ? ui->sel_sub : 1;

	/* Sub-section selector buttons for Col 1 */
	int y = 24;
	if (cell->sub_count > 1) {
		for (int s = 1; s <= cell->sub_count; s++) {
			char sl[8];
			snprintf(sl, sizeof(sl), "S%d%s", s, cell->slot_item[s - 1] >= 0 ? "*" : "");
			int active = (s == sub);
			draw_button(fb, sx + (s - 1) * 38, y, 35, 20, sl,
			            active ? act_bg : bbg, active ? white : bbd,
			            active ? dark : white);
		}
	} else {
		draw_text(fb, sx, y + 6, "SINGLE BIN", rgb565(140, 155, 180));
	}
	y += 28;

	/* Item details card */
	fill_rect(fb, sx, y, sw, 68, rgb565(34, 42, 58));
	draw_rect_outline(fb, sx, y, sw, 68, rgb565(74, 88, 114));

	int idx = cell->slot_item[sub - 1];
	if (idx >= 0) {
		const PicoItem *it = &st->items[idx];
		char line1[24], line2[24], line3[32];
		snprintf(line1, sizeof(line1), "%.17s", it->category);
		snprintf(line2, sizeof(line2), "%.17s", it->name);
		snprintf(line3, sizeof(line3), "%ld %.9s", (long)it->quantity, it->unit);
		line3[17] = '\0';
		draw_text(fb, sx + 5, y + 8, line1, rgb565(90, 205, 240));
		draw_text(fb, sx + 5, y + 24, line2, white);
		draw_text(fb, sx + 5, y + 46, line3, rgb565(145, 235, 170));
	} else {
		draw_text(fb, sx + 12, y + 30, "(EMPTY SLOT)", rgb565(135, 150, 175));
	}
	y += 78;

	/* Stock +/- buttons */
	draw_text(fb, sx, y, "ADJUST STOCK:", rgb565(165, 180, 205));
	y += 12;
	draw_button(fb, sx,      y, 26, 26, "-10", rgb565(120, 50, 56), bbd, white);
	draw_button(fb, sx + 28, y, 26, 26, "-1",  rgb565(120, 50, 56), bbd, white);
	draw_button(fb, sx + 58, y, 26, 26, "+1",  rgb565(44, 112, 74), bbd, white);
	draw_button(fb, sx + 86, y, 26, 26, "+10", rgb565(44, 112, 74), bbd, white);
	y += 36;

	/* Next / Prev occupied item shortcut */
	draw_button(fb, sx,      y, 54, 24, "PREV", bbg, bbd, white);
	draw_button(fb, sx + 58, y, 54, 24, "NEXT", bbg, bbd, white);
	y += 30;
	draw_button(fb, sx,      y, sw, 20, "RESET VIEW", bbg, bbd, white);
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void cycle_occupied_item(const PicoStorage *st, PicoUIState *ui, int dir)
{
	if (st->item_count <= 0) return;
	int cur = -1;
	const PicoCell *cell = &st->grid[ui->sel_layer - 1][ui->sel_row - 1][ui->sel_col - 1];
	if (ui->sel_sub >= 1 && ui->sel_sub <= cell->sub_count) {
		cur = cell->slot_item[ui->sel_sub - 1];
	}
	int next = (cur < 0) ? 0 : (cur + dir + st->item_count) % st->item_count;
	const PicoItem *it = &st->items[next];
	if (it->col >= 1 && it->col <= PICO_GRID_COLS &&
	    it->row >= 1 && it->row <= PICO_GRID_ROWS &&
	    it->layer >= 1 && it->layer <= PICO_GRID_LAYERS) {
		ui->sel_col = it->col;
		ui->sel_row = it->row;
		ui->sel_layer = it->layer;
		ui->sel_sub = it->sub;
	}
}

void pico_handle_tap(PicoStorage *st, PicoUIState *ui, int tx, int ty)
{
	int by = DISP_H - 26;

	/* Bottom 3D toolbar */
	if (in_rect(tx, ty, 4, by, 30, 22)) {
		ui->yaw -= 0.32f;
		return;
	}
	if (in_rect(tx, ty, 38, by, 30, 22)) {
		ui->yaw += 0.32f;
		return;
	}
	for (int i = 0; i < 4; i++) {
		if (in_rect(tx, ty, 74 + i * 30, by, 28, 22)) {
			ui->layer_filter = i;
			return;
		}
	}

	/* Sidebar controls */
	int sx = SIDEBAR_X + 6;
	int sw = SIDEBAR_W - 12;
	PicoCell *cell = &st->grid[ui->sel_layer - 1][ui->sel_row - 1][ui->sel_col - 1];

	if (cell->sub_count > 1) {
		for (int s = 1; s <= cell->sub_count; s++) {
			if (in_rect(tx, ty, sx + (s - 1) * 38, 24, 35, 20)) {
				ui->sel_sub = s;
				return;
			}
		}
	}

	int ay = 24 + 28 + 78 + 12;
	const int deltas[4] = { -10, -1, +1, +10 };
	const int xs[4] = { sx, sx + 28, sx + 58, sx + 86 };
	for (int i = 0; i < 4; i++) {
		if (in_rect(tx, ty, xs[i], ay, 26, 26)) {
			int idx = cell->slot_item[ui->sel_sub - 1];
			if (idx >= 0) {
				st->items[idx].quantity += deltas[i];
				if (st->items[idx].quantity < 0) st->items[idx].quantity = 0;
				ui->dirty_save = 1;
			}
			return;
		}
	}

	int ny = ay + 36;
	if (in_rect(tx, ty, sx, ny, 54, 24)) {
		cycle_occupied_item(st, ui, -1);
		return;
	}
	if (in_rect(tx, ty, sx + 58, ny, 54, 24)) {
		cycle_occupied_item(st, ui, +1);
		return;
	}
	if (in_rect(tx, ty, sx, ny + 30, sw, 20)) {
		ui->yaw = 0.62f;
		ui->pitch = 0.42f;
		ui->layer_filter = 0;
		return;
	}

	/* Tap inside 3D viewport: pick nearest projected bin center (prefer closer depth) */
	if (tx < VIEW3D_W && ty < by) {
		float best_score = 1e9f;
		int bc = 0, br = 0, bl = 0, bs = 0;
		for (int l = 1; l <= PICO_GRID_LAYERS; l++) {
			if (ui->layer_filter != 0 && ui->layer_filter != l) continue;
			for (int r = 1; r <= PICO_GRID_ROWS; r++) {
				for (int c = 1; c <= PICO_GRID_COLS; c++) {
					int subs = st->grid[l - 1][r - 1][c - 1].sub_count;
					for (int s = 1; s <= subs; s++) {
						RenderBox box;
						build_box_geom(st, ui, c, r, l, s, &box);
						ProjPt pt = project_point(box.center, ui);
						int dx = pt.x - tx;
						int dy = pt.y - ty;
						float dist2 = (float)(dx * dx + dy * dy);
						if (dist2 < 24.0f * 24.0f) {
							float score = dist2 + box.cam_depth * 6.0f;
							if (score < best_score) {
								best_score = score;
								bc = c; br = r; bl = l; bs = s;
							}
						}
					}
				}
			}
		}
		if (bc > 0) {
			ui->sel_col = bc;
			ui->sel_row = br;
			ui->sel_layer = bl;
			ui->sel_sub = bs;
		}
	}
}
