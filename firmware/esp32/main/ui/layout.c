#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_timer.h"

#include "cycle_icons.h"
#include "flags.h"
#include "display.h"
#include "layout.h"
#include "settings.h"
#include "tariff_state.h"
#include "splash.h"
#include "wallclock.h"
#include "wave.h"

#define TEXT_MAX		96
#define SHORT_MAX		40
#define MSG_US			3000000

// Visible area behind the front bezel (test pattern photo, rev 2.4): about 5 px hidden left, right and top, 3 px
// at the bottom. Padding keeps about 7..10 px visible margin.
#define PAD_LEFT		15
#define PAD_RIGHT		12
#define PAD_TOP			12
#define PAD_BOTTOM		12
#define CONTENT_W		(LCD_H_RES - PAD_LEFT - PAD_RIGHT)

// Vertical grid in content coordinates (0..216)
#define Y_OVER			30
#define Y_TITLE			49
#define GAP_TITLE		4	// title line box to body
#define GAP_ROW			10	// text to chip row
#define Y_BIG			90
#define Y_WAVE			145
#define Y_DOTS			166
#define ROW_H			28
#define CONS_W			80
#define CONS_PILL_H		18
#define CONS_GAP		2
#define CONS_TOTAL_H		(CONS_PILL_H * 3 + CONS_GAP * 2)
#define TAG_GAP			6
#define KEYBAR_H		34
#define BUTTON_GAP		8
#define DOTS_H			8
#define DOT			6
#define DOT_ACTIVE		16
#define DOT_GAP			6

#define TANK_W			18
#define TANK_H			22	// same height as the cassette
#define TANK_RADIUS		3
#define TANK_GAP		2	// air above water
#define SB_GAP			8	// between the symbols on the right
#define DROP_W			6
#define DROP_H			8
#define BIG_TANK_W		60
#define BIG_TANK_H		74
#define BIG_TANK_RADIUS		8
#define BIG_TANK_GAP		5
#define BIG_DROP_W		22
#define BIG_DROP_H		28
#define CASS_W			32
#define CASS_H			22
#define CASS_DIGIT_W		8
#define CASS_RIM		4	// frame radius and border
#define NOTCH_W			10
#define NOTCH_H			5

struct role_col {
	uint32_t fg, cont, on_cont;
};

static const struct role_col roles[ROLE_COUNT] = {
	[ROLE_NORMAL]	= { COL_PRIMARY, COL_PRIMARY_CONT, COL_ON_PRIMARY_CONT },
	[ROLE_WARN]	= { COL_WARN, COL_WARN_CONT, COL_ON_WARN_CONT },
	[ROLE_ERROR]	= { COL_ERROR, COL_ERROR_CONT, COL_ON_ERROR_CONT },
};

struct tagged {
	const char *icon;
	char text[SHORT_MAX];
};

// Frame description, filled by the screen
static struct frame {
	char text[SL_COUNT][TEXT_MAX];
	const char *icon;
	enum role role;
	bool hero;
	bool time_pick, time_hour;
	unsigned time_h, time_m;
	struct tagged meta;
	char aside[SHORT_MAX];
	char big[16], unit[24];
	bool big_tank, big_full;
	unsigned chips, segs;
	struct tagged chip[LAY_CHIPS], chip_end;
	bool compact, has_cons;
	const char *cons_icon[3];
	char cons_text[3][SHORT_MAX];
	int seg_sel;
	char seg[LAY_SEGS][SHORT_MAX];
	const lv_image_dsc_t *const *seg_img;	// non-NULL: icon row instead of text
	int progress;
	bool wavy;
	unsigned sel, n;
	int mark;
	bool list, back, wrap;
	enum str_id ok, option[2];
	int option_sel;
	bool splash;
	bool qr;
} f;

static struct {
	lv_obj_t *clock, *right, *wifi, *tank, *tank_fill, *drop, *cass, *cass_frame, *cass_notch, *cass_count;
} sb;

struct tag_obj {
	lv_obj_t *box, *icon, *text;
};

static lv_obj_t *txt[SL_COUNT], *icon, *big_row, *big[2], *unit;
static lv_obj_t *bg_icon;	// full-screen layer under the labels, draws the RGB565 cycle watermark
static const struct cycle_icon_art *bg_icon_art;
static lv_obj_t *time_row, *time_h, *time_sep, *time_m;
static lv_obj_t *big_tank, *big_tank_fill, *big_tank_drop;
static struct tag_obj meta, chip[LAY_CHIPS], chip_end;
static lv_obj_t *aside, *segs, *seg[LAY_SEGS], *seg_txt[LAY_SEGS], *seg_ic[LAY_SEGS];
static int32_t text_x;		// text column: right of the title icon
static lv_obj_t *chip_row;
static lv_obj_t *cons_row;		// consumption pills on the right of the header
static struct tag_obj cons[3];
static lv_obj_t *wave, *dots;
static lv_obj_t *splash;		// full-screen logo overlay, last child so it covers the frame
static lv_obj_t *qr_overlay, *qr_title, *qr_detail, *qr_back;
static uint8_t qr_modules[QR_SIZE][QR_SIZE];
#define QR_SCALE	5
#define QR_PIX		(QR_SIZE * QR_SCALE)
#define QR_X		((LCD_H_RES - QR_PIX) / 2)
#define QR_Y		20
static lv_obj_t *keybar, *key_left, *key_right, *btn[2], *btn_txt[2], *snack, *snack_txt;
static char msg[48];
static int64_t msg_until;

static void visible(lv_obj_t *o, bool show)
{
	if (show == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
		if (show)
			lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
		else
			lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
	}
}

static void set_text(lv_obj_t *l, const char *s)
{
	if (strcmp(lv_label_get_text(l), s))
		lv_label_set_text(l, s);
}

static void text_colour(lv_obj_t *o, uint32_t rgb)
{
	lv_color_t c = lv_color_hex(rgb);

	if (!lv_color_eq(lv_obj_get_style_text_color(o, 0), c))
		lv_obj_set_style_text_color(o, c, 0);
}

static void bg_colour(lv_obj_t *o, uint32_t rgb)
{
	lv_color_t c = lv_color_hex(rgb);

	if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), c))
		lv_obj_set_style_bg_color(o, c, 0);
}

static void border_colour(lv_obj_t *o, uint32_t rgb)
{
	lv_color_t c = lv_color_hex(rgb);

	if (!lv_color_eq(lv_obj_get_style_border_color(o, 0), c))
		lv_obj_set_style_border_color(o, c, 0);
}

// ---- status bar ----

// Circle at the bottom, triangle to the tip; tangent points at 30 degrees
static void drop_draw(lv_event_t *e)
{
	lv_obj_t *o = lv_event_get_target(e);
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_color_t col = lv_color_hex((uintptr_t)lv_obj_get_user_data(o));
	lv_area_t a;
	lv_draw_rect_dsc_t rd;
	lv_draw_triangle_dsc_t td;
	int32_t w, r;

	lv_obj_get_coords(o, &a);
	w = a.x2 - a.x1 + 1;
	r = w / 2;
	lv_draw_rect_dsc_init(&rd);
	rd.bg_color = col;
	rd.radius = LV_RADIUS_CIRCLE;
	lv_area_t c = { a.x1, a.y2 - w + 1, a.x2, a.y2 };
	lv_draw_rect(layer, &rd, &c);

	lv_draw_triangle_dsc_init(&td);
	td.bg_color = col;
	td.p[0].x = a.x1 + r;
	td.p[0].y = a.y1;
	td.p[1].x = a.x1 + r - r * 866 / 1000;
	td.p[1].y = a.y2 - r - r / 2;
	td.p[2].x = a.x1 + r + r * 866 / 1000;
	td.p[2].y = td.p[1].y;
	lv_draw_triangle(layer, &td);
}

// Cassette: closed box with notch. Reservoir: tub open at the top (frame top edge moved out of the clip area),
// rim below the corner radius of the tank symbol, wider for long counts
static void counter_shape(bool cassette, size_t digits)
{
	int32_t w = CASS_W + (digits > 3 ? (digits - 3) * CASS_DIGIT_W : 0);
	int32_t top = cassette ? 0 : TANK_RADIUS;
	int32_t y = cassette ? 0 : -CASS_RIM;

	if (lv_obj_get_y(sb.cass_frame) != y) {
		lv_obj_set_style_margin_top(sb.cass, top, 0);
		lv_obj_set_height(sb.cass, CASS_H - top);
		lv_obj_set_y(sb.cass_frame, y);
		lv_obj_set_height(sb.cass_frame, CASS_H - top - y);
	}
	if (lv_obj_get_width(sb.cass) != w)
		lv_obj_set_width(sb.cass, w);
}

// Clock (only with valid wall time) left; cassette or reservoir with remaining cycles, tank full and Wi-Fi right
static void status_bar(const struct app_state *s)
{
	bool cassette = s->link.status_valid && s->cart_valid && s->cart.present;
	bool counter = cassette || (s->link.status_valid && s->reservoir);
	bool full = s->link.st.inputs & LINK_IN_TANK_FULL;
	uintptr_t drop_col = full ? COL_ON_SURFACE : COL_DIM;
	char clock[8] = "", count[8];
	struct tm tm;

	if (wallclock_local(time(NULL), &tm))
		snprintf(clock, sizeof(clock), "%02d:%02d", tm.tm_hour, tm.tm_min);
	set_text(sb.clock, clock);
	text_colour(sb.wifi, s->wifi_up ? COL_ON_SURFACE : COL_DIM);
	visible(sb.tank, s->link.status_valid && settings_get(SET_FILL) == LINK_FILL_NV);
	visible(sb.tank_fill, full);
	if (drop_col != (uintptr_t)lv_obj_get_user_data(sb.drop)) {
		lv_obj_set_user_data(sb.drop, (void *)drop_col);
		lv_obj_invalidate(sb.drop);
	}
	visible(sb.cass, counter);
	visible(sb.cass_notch, cassette);
	if (counter) {
		int left = cassette ? s->cart.count : s->reservoir_left;
		bool empty = cassette ? !left : s->reservoir_full && left <= 0;
		uint32_t c = empty ? COL_ERROR : COL_ON_SURFACE;

		snprintf(count, sizeof(count), "%d", left);
		set_text(sb.cass_count, count);
		counter_shape(cassette, strlen(count));
		border_colour(sb.cass_frame, c);
		border_colour(sb.cass_notch, c);
		text_colour(sb.cass_count, c);
	}
}

// ---- frame ----

void lay_begin(const struct app_state *s)
{
	status_bar(s);
	memset(&f, 0, sizeof(f));
	f.progress = -1;
	f.option_sel = -1;
	f.mark = -1;
}

void lay_text(enum slot sl, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(f.text[sl], TEXT_MAX, fmt, ap);
	va_end(ap);
}

void lay_str(enum slot sl, enum str_id id)
{
	snprintf(f.text[sl], TEXT_MAX, "%s", str(id));
}

void lay_role(enum role r)
{
	f.role = r < ROLE_COUNT ? r : ROLE_NORMAL;
}

void lay_icon(const char *i)
{
	f.icon = i;
}

void lay_hero(void)
{
	f.hero = true;
}

void lay_compact(void)
{
	f.compact = true;
}

static void tag(struct tagged *t, const char *i, const char *fmt, va_list ap)
{
	t->icon = i;
	vsnprintf(t->text, SHORT_MAX, fmt, ap);
}

void lay_meta(const char *i, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	tag(&f.meta, i, fmt, ap);
	va_end(ap);
}

void lay_big(const char *value, const char *unit_text)
{
	snprintf(f.big, sizeof(f.big), "%s", value);
	snprintf(f.unit, sizeof(f.unit), "%s", unit_text);
}

void lay_big_tank(bool full)
{
	f.big_tank = true;
	f.big_full = full;
}

void lay_aside(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(f.aside, SHORT_MAX, fmt, ap);
	va_end(ap);
}

void lay_chip(const char *i, const char *fmt, ...)
{
	va_list ap;

	if (f.chips >= LAY_CHIPS)
		return;
	va_start(ap, fmt);
	tag(&f.chip[f.chips++], i, fmt, ap);
	va_end(ap);
}

void lay_chip_end(const char *i, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	tag(&f.chip_end, i, fmt, ap);
	va_end(ap);
}

void lay_segments(unsigned sel, unsigned n, const char *const *labels)
{
	f.segs = n > LAY_SEGS ? LAY_SEGS : n;
	f.seg_sel = sel;
	f.seg_img = NULL;
	for (unsigned i = 0; i < f.segs; i++)
		snprintf(f.seg[i], SHORT_MAX, "%s", labels[i]);
}

void lay_segments_flags(unsigned sel, unsigned n, const lv_image_dsc_t *const *imgs)
{
	f.segs = n > LAY_SEGS ? LAY_SEGS : n;
	f.seg_sel = sel;
	f.seg_img = imgs;
}

_Static_assert(LAY_PROGRESS_MAX == WAVE_MAX, "progress scale");

void lay_progress(unsigned value, bool wavy)
{
	f.progress = value > LAY_PROGRESS_MAX ? LAY_PROGRESS_MAX : value;
	f.wavy = wavy;
}

void lay_time(unsigned hour, unsigned minute, bool hour_active)
{
	f.time_pick = true;
	f.time_hour = hour_active;
	f.time_h = hour % 24;
	f.time_m = minute % 60;
}

void lay_list(unsigned sel, unsigned n, bool back)
{
	f.list = true;
	f.sel = sel;
	f.n = n;
	f.back = back;
}

void lay_list_wrap(unsigned sel, unsigned n)
{
	lay_list(sel, n, false);
	f.wrap = true;
}

void lay_list_mark(unsigned entry)
{
	f.mark = entry;
}

void lay_ok(enum str_id action)
{
	f.ok = action;
}

void lay_options(unsigned sel, enum str_id a, enum str_id b)
{
	f.option_sel = sel ? 1 : 0;
	f.option[0] = a;
	f.option[1] = b;
}

void lay_msg(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);
	msg_until = esp_timer_get_time() + MSG_US;
}

// Splash frame: the logo covers the whole screen, the normal frame is not applied until it ends
void lay_splash(void)
{
	f.splash = true;
}

static void set_font(lv_obj_t *o, const lv_font_t *font)
{
	if (lv_obj_get_style_text_font(o, 0) != font)
		lv_obj_set_style_text_font(o, font, 0);
}

// Title font: hero on main menu entries, headline otherwise; one step smaller if the text does not fit (fault
// texts) instead of being cut off. Smaller fonts keep the baseline of the headline.
static void fit_title(int32_t w)
{
	static const lv_font_t *const steps[] = { &font_hero, &font_headline, &font_title };
	static const lv_font_t *const compact_steps[] = { &font_hero_big, &font_headline, &font_title };
	const lv_font_t *const *st = f.compact ? compact_steps : steps;
	const char *t = f.text[SL_TITLE];
	unsigned i = f.compact || f.hero ? 0 : 1;

	while (i + 1 < sizeof(steps) / sizeof(steps[0]) && lv_text_get_width(t, strlen(t), st[i], 0) > w)
		i++;
	if (lv_obj_get_style_text_font(txt[SL_TITLE], 0) != st[i]) {
		set_font(txt[SL_TITLE], st[i]);
		lv_obj_set_style_translate_y(txt[SL_TITLE], i == 2 ? 4 : 0, 0);
	}
}

static void bg_icon_draw(lv_event_t *e)
{
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_draw_image_dsc_t d;
	lv_area_t a;

	if (!bg_icon_art)
		return;
	lv_draw_image_dsc_init(&d);
	d.src = bg_icon_art->img;
	a.x1 = bg_icon_art->x;
	a.y1 = bg_icon_art->y;
	a.x2 = a.x1 + bg_icon_art->img->header.w - 1;
	a.y2 = a.y1 + bg_icon_art->img->header.h - 1;
	lv_draw_image(layer, &d, &a);
}

static void seg_flag_draw(lv_event_t *e)
{
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_draw_image_dsc_t d;
	lv_area_t a;
	const lv_image_dsc_t *img = f.seg_img[(uintptr_t)lv_event_get_user_data(e)];

	if (!img)
		return;
	lv_obj_get_coords(lv_event_get_target(e), &a);
	lv_draw_image_dsc_init(&d);
	d.src = img;
	a.x2 = a.x1 + img->header.w - 1;
	a.y2 = a.y1 + img->header.h - 1;
	lv_draw_image(layer, &d, &a);
}

static void apply_title(void)
{
	const struct role_col *rc = &roles[f.role];
	const lv_font_t *icon_font = f.hero ? &font_icon : &font_headline;
	int32_t x = 0, w = CONTENT_W;

	set_text(icon, f.icon ? f.icon : "");
	visible(icon, false);
	visible(bg_icon, false);
	bg_icon_art = NULL;
	if (f.compact) {
		if (f.icon) {
			const struct cycle_icon_art *art = cycle_icon_art(f.icon);

			if (art) {
				bg_icon_art = art;
				visible(bg_icon, true);
				lv_obj_invalidate(bg_icon);
			}
		}
		if (f.has_cons)
			w -= CONS_W + 6;
	} else if (f.icon) {
		text_colour(icon, rc->fg);
		set_font(icon, icon_font);
		lv_obj_set_pos(icon, 0, Y_TITLE);
		visible(icon, true);
		x = lv_text_get_width(f.icon, strlen(f.icon), icon_font, 0) + 10;
	}
	if (lv_obj_get_x(txt[SL_TITLE]) != x)
		lv_obj_set_x(txt[SL_TITLE], x);
	if (lv_obj_get_style_width(txt[SL_TITLE], 0) != w - x)
		lv_obj_set_width(txt[SL_TITLE], w - x);
	text_colour(txt[SL_TITLE], f.role == ROLE_NORMAL ? COL_ON_SURFACE : rc->fg);
	if (f.time_pick) {
		char hb[4], mb[4];
		uint32_t active = f.role == ROLE_NORMAL ? COL_PRIMARY : rc->fg;

		visible(txt[SL_TITLE], false);
		visible(time_row, true);
		snprintf(hb, sizeof(hb), "%02u", f.time_h);
		snprintf(mb, sizeof(mb), "%02u", f.time_m);
		set_text(time_h, hb);
		set_text(time_sep, ":");
		set_text(time_m, mb);
		set_font(time_h, f.time_hour ? &font_headline : &font_title);
		set_font(time_m, f.time_hour ? &font_title : &font_headline);
		text_colour(time_h, f.time_hour ? active : COL_DIM);
		text_colour(time_m, f.time_hour ? COL_DIM : active);
		text_colour(time_sep, COL_DIM);
		lv_obj_set_pos(time_row, x, Y_TITLE);
		// Smaller parts sit on the baseline of the large one
		lv_obj_set_style_translate_y(time_h, f.time_hour ? 0 : -1, 0);
		lv_obj_set_style_translate_y(time_m, f.time_hour ? -1 : 0, 0);
		lv_obj_set_style_translate_y(time_sep, -1, 0);
		text_x = x;
		for (int i = 0; i < SL_COUNT; i++)
			if (i != SL_TITLE)
				set_text(txt[i], f.text[i]);
		return;
	}
	visible(txt[SL_TITLE], true);
	visible(time_row, false);
	set_font(txt[SL_DETAIL], f.compact ? &font_label : &font_body);
	fit_title(w - x);
	text_x = x;
	for (int i = 0; i < SL_COUNT; i++)
		set_text(txt[i], f.text[i]);
}

static void apply_tag(struct tag_obj *o, const struct tagged *t, uint32_t icon_colour)
{
	visible(o->box, t->text[0]);
	if (!t->text[0])
		return;
	set_text(o->icon, t->icon ? t->icon : "");
	visible(o->icon, t->icon);
	text_colour(o->icon, icon_colour);
	set_text(o->text, t->text);
}

// The last two characters (seconds) are a label of their own: a change of the seconds redraws and transfers only
// that part, not the whole value (digits are tabular, the split does not move them)
static void split_big(void)
{
	size_t n = strlen(f.big), k = n > 2 ? n - 2 : 0;
	char head[sizeof(f.big)];

	memcpy(head, f.big, k);
	head[k] = 0;
	set_text(big[0], head);
	set_text(big[1], f.big + k);
}

static void set_y(lv_obj_t *o, int32_t y)
{
	if (lv_obj_get_y(o) != y)
		lv_obj_set_y(o, y);
}

static void set_x(lv_obj_t *o, int32_t x)
{
	if (lv_obj_get_x(o) != x) {
		lv_obj_set_x(o, x);
		lv_obj_set_width(o, CONTENT_W - x);
	}
}

static int32_t flow_text(enum slot sl, int32_t y)
{
	if (!f.text[sl][0])
		return y;
	set_y(txt[sl], y);
	return y + lv_font_get_line_height(lv_obj_get_style_text_font(txt[sl], 0));
}

// Body, segments, detail and chips follow the title in this order, so related content stays together. Texts
// start at the text column of the title (right of its icon).
static void flow(void)
{
	const lv_font_t *tf = f.time_pick ? &font_headline : lv_obj_get_style_text_font(txt[SL_TITLE], 0);
	int32_t y;

	set_x(txt[SL_OVER], text_x);
	set_x(txt[SL_BODY], text_x);
	set_x(txt[SL_DETAIL], text_x);
	if (f.compact) {
		int32_t cons_end = f.has_cons ? Y_OVER + CONS_TOTAL_H : 0;

		y = Y_TITLE + lv_font_get_line_height(tf) + 2; // description close to the cycle title
		if (cons_end && y < cons_end + 4)
			y = cons_end + 4;
		y = flow_text(SL_DETAIL, y);
		lv_obj_set_pos(chip_row, 0, y + 4);
		lv_obj_align(chip_end.box, LV_ALIGN_TOP_RIGHT, 0, y + 4);
		return;
	}
	y = Y_TITLE + lv_font_get_line_height(tf) + GAP_TITLE;
	y = flow_text(SL_BODY, y);
	if (f.segs) {
		set_y(segs, y + GAP_ROW - GAP_TITLE);
		y += GAP_ROW - GAP_TITLE + ROW_H + 2 + GAP_ROW;
	}
	y = flow_text(SL_DETAIL, y);
	if (f.text[SL_BODY][0] || f.text[SL_DETAIL][0] || f.segs)
		y += GAP_ROW;
	else
		y += GAP_ROW - GAP_TITLE;
	set_y(chip_row, y);
	set_y(chip_end.box, y);
}

// Three small stacked consumption pills on the right of the header
static void apply_cons(void)
{
	bool show = f.compact && f.has_cons;
	struct tagged t;

	visible(cons_row, show);
	if (!show)
		return;
	for (int i = 0; i < 3; i++) {
		memset(&t, 0, sizeof(t));
		t.icon = f.cons_icon[i];
		snprintf(t.text, sizeof(t.text), "%s", f.cons_text[i]);
		apply_tag(&cons[i], &t, COL_PRIMARY);
	}
}

static void apply_segments(void)
{
	char buf[SHORT_MAX + 8];

	visible(segs, f.segs);
	for (unsigned i = 0; i < LAY_SEGS; i++) {
		bool on = (int)i == f.seg_sel;

		visible(seg[i], i < f.segs);
		visible(seg_ic[i], i < f.segs && f.seg_img);
		if (!f.seg_img)
			visible(seg_txt[i], i < f.segs);
		if (i >= f.segs)
			continue;
		if (!f.seg_img) {
			snprintf(buf, sizeof(buf), "%s%s", on && f.segs <= 3 ? ICON_CHECK "  " : "", f.seg[i]);
			set_text(seg_txt[i], buf);
			text_colour(seg_txt[i], on ? COL_ON_SURFACE : COL_ON_SURFACE_VAR);
		}
		lv_obj_set_style_bg_opa(seg[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
		bg_colour(seg[i], roles[f.role].cont);
	}
}

// Duration/temperature/finish pills: normal screens keep the plain outline pills; the compact cycle
// screen uses slightly larger opaque white pills
static void style_chips(bool compact)
{
	lv_obj_set_size(chip_row, CONTENT_W, compact ? 26 : ROW_H);
	lv_obj_set_style_pad_column(chip_row, compact ? 6 : 8, 0);
	for (int i = 0; i <= LAY_CHIPS; i++) {
		struct tag_obj *t = i < LAY_CHIPS ? &chip[i] : &chip_end;

		set_font(t->icon, compact ? &font_pillicon : &font_body);
		set_font(t->text, &font_label);
		lv_obj_set_style_pad_column(t->box, compact ? 4 : TAG_GAP, 0);
		lv_obj_set_size(t->box, LV_SIZE_CONTENT, compact ? 26 : ROW_H);
		lv_obj_set_style_bg_opa(t->box, compact ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
		if (compact)
			bg_colour(t->box, 0xffffff);
		border_colour(t->box, COL_OUTLINE_VAR);
		lv_obj_set_style_radius(t->box, 8, 0);
		lv_obj_set_style_pad_hor(t->box, 8, 0);
	}
}

static void apply_values(void)
{
	const struct role_col *rc = &roles[f.role];

	visible(big_row, f.big[0] && !f.big_tank);
	if (f.big_tank) {
		visible(big_tank_fill, f.big_full);
		lv_obj_set_user_data(big_tank_drop, (void *)(uintptr_t)(f.big_full ? COL_ON_SURFACE : COL_DIM));
		lv_obj_invalidate(big_tank_drop);
	}
	visible(big_tank, f.big_tank);
	visible(txt[SL_BODY], !f.big[0] && !f.big_tank);
	visible(txt[SL_DETAIL], !f.big[0] && !f.big_tank);
	split_big();
	set_text(unit, f.unit);
	apply_tag(&meta, &f.meta, COL_ON_SURFACE_VAR);
	visible(aside, f.aside[0]);
	set_text(aside, f.aside);
	apply_segments();
	style_chips(f.compact);
	apply_tag(&chip_end, &f.chip_end, rc->fg);
	visible(chip_row, f.chips);
	for (unsigned i = 0; i < LAY_CHIPS; i++) {
		static const struct tagged none;

		apply_tag(&chip[i], i < f.chips ? &f.chip[i] : &none, rc->fg);
	}
	apply_cons();
}

// Page dots: one object drawn directly, the active dot elongated
static struct {
	unsigned sel, n;
	int mark;
	uint32_t colour;
} dots_shown;

static void dots_draw(lv_event_t *e)
{
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_draw_rect_dsc_t d;
	lv_area_t a, r;
	int32_t w = (dots_shown.n - 1) * (DOT + DOT_GAP) + DOT_ACTIVE, x;

	lv_obj_get_coords(lv_event_get_target(e), &a);
	x = (a.x1 + a.x2 + 1 - w) / 2;
	lv_draw_rect_dsc_init(&d);
	d.radius = LV_RADIUS_CIRCLE;
	for (unsigned i = 0; i < dots_shown.n; i++) {
		bool on = i == dots_shown.sel;

		d.bg_color = lv_color_hex(on ? dots_shown.colour : (int)i == dots_shown.mark ? COL_WARN :
					  COL_OUTLINE_VAR);
		r.x1 = x;
		r.x2 = x + (on ? DOT_ACTIVE : DOT) - 1;
		r.y1 = (a.y1 + a.y2 + 1 - DOT) / 2;
		r.y2 = r.y1 + DOT - 1;
		lv_draw_rect(layer, &d, &r);
		x = r.x2 + 1 + DOT_GAP;
	}
}

static void dots_set(unsigned sel, unsigned n, int mark, uint32_t colour)
{
	if (sel == dots_shown.sel && n == dots_shown.n && mark == dots_shown.mark && colour == dots_shown.colour)
		return;
	dots_shown.sel = sel;
	dots_shown.n = n;
	dots_shown.mark = mark;
	dots_shown.colour = colour;
	lv_obj_invalidate(dots);
}

static void apply_progress(void)
{
	const struct role_col *rc = &roles[f.role];

	visible(wave, f.progress >= 0);
	if (f.progress >= 0)
		wave_set(wave, f.progress, rc->fg, rc->cont, f.wavy);
	visible(dots, f.list && f.n > 1);
	dots_set(f.sel, f.n, f.mark, rc->fg);
}

// Filled button: selected option or the single action; outlined: the other option
static void button(int i, enum str_id label, bool filled, int32_t w, lv_align_t align)
{
	const struct role_col *rc = &roles[f.role];

	visible(btn[i], true);
	set_text(btn_txt[i], str(label));
	lv_obj_set_style_bg_opa(btn[i], filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
	bg_colour(btn[i], rc->fg);
	lv_obj_set_style_border_width(btn[i], filled ? 0 : 1, 0);
	text_colour(btn_txt[i], filled ? COL_ON_PRIMARY : COL_ON_SURFACE_VAR);
	if (lv_obj_get_style_width(btn[i], 0) != w)
		lv_obj_set_width(btn[i], w);
	lv_obj_align(btn[i], align, 0, 0);
}

static void apply_keys(void)
{
	bool snackbar = esp_timer_get_time() < msg_until;
	bool first = f.list && !f.wrap && !f.sel, last = f.list && !f.wrap && f.sel + 1 >= f.n;
	int32_t half = (CONTENT_W - BUTTON_GAP) / 2;

	visible(snack, snackbar);
	if (snackbar) {
		set_text(snack_txt, msg);
		visible(btn[0], false);
		visible(btn[1], false);
		visible(key_left, false);
		visible(key_right, false);
		return;
	}
	if (f.option_sel >= 0) {
		button(0, f.option[0], f.option_sel == 0, half, LV_ALIGN_LEFT_MID);
		button(1, f.option[1], f.option_sel == 1, half, LV_ALIGN_RIGHT_MID);
	} else {
		visible(btn[0], f.ok);
		visible(btn[1], false);
		if (f.ok)
			button(0, f.ok, true, LV_SIZE_CONTENT, LV_ALIGN_CENTER);
	}
	visible(key_left, f.list && f.option_sel < 0 && (!first || f.back));
	visible(key_right, f.list && f.option_sel < 0 && !last);
	if (first) {
		char b[24];

		snprintf(b, sizeof(b), ICON_LEFT "  %s", str(S_BACK));
		set_text(key_left, b);
	} else {
		set_text(key_left, ICON_LEFT);
	}
}

void lay_end(void)
{
	if (f.splash) {
		visible(splash, true);
		visible(qr_overlay, false);
		return;
	}
	visible(splash, false);
	visible(qr_overlay, f.qr);
	apply_title();
	flow();
	apply_values();
	apply_progress();
	apply_keys();
}

// ---- build ----

static lv_obj_t *box(lv_obj_t *parent)
{
	lv_obj_t *o = lv_obj_create(parent);

	lv_obj_remove_style_all(o);
	lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
	return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t colour)
{
	lv_obj_t *l = lv_label_create(parent);

	lv_obj_set_style_text_font(l, font, 0);
	lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
	lv_label_set_text(l, "");
	return l;
}

static lv_obj_t *line_label(lv_obj_t *parent, const lv_font_t *font, uint32_t colour, int32_t y)
{
	lv_obj_t *l = label(parent, font, colour);

	lv_obj_set_width(l, CONTENT_W);
	lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
	lv_obj_set_pos(l, 0, y);
	return l;
}

static void flex_row(lv_obj_t *o, int32_t gap, lv_flex_align_t main)
{
	lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(o, main, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(o, gap, 0);
}

static void status_bar_build(lv_obj_t *scr)
{
	sb.clock = label(scr, &font_title, COL_ON_SURFACE);
	lv_obj_align(sb.clock, LV_ALIGN_TOP_LEFT, 0, 0);

	// Hidden symbols leave no gap
	sb.right = box(scr);
	lv_obj_set_size(sb.right, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_align(sb.right, LV_ALIGN_TOP_RIGHT, 0, 0);
	lv_obj_set_flex_flow(sb.right, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(sb.right, SB_GAP, 0);

	sb.cass = box(sb.right);
	sb.tank = box(sb.right);
	sb.wifi = label(sb.right, &font_title, COL_ON_SURFACE);
	lv_label_set_text(sb.wifi, ICON_WIFI);

	lv_obj_set_size(sb.tank, TANK_W, TANK_H);
	lv_obj_set_style_border_width(sb.tank, 2, 0);
	lv_obj_set_style_border_color(sb.tank, lv_color_hex(COL_ON_SURFACE), 0);
	lv_obj_set_style_radius(sb.tank, TANK_RADIUS, 0);
	lv_obj_set_style_pad_top(sb.tank, TANK_GAP, 0);
	lv_obj_add_flag(sb.tank, LV_OBJ_FLAG_HIDDEN);

	sb.tank_fill = box(sb.tank);
	lv_obj_set_size(sb.tank_fill, lv_pct(100), lv_pct(100));
	lv_obj_set_style_bg_color(sb.tank_fill, lv_color_hex(COL_PRIMARY), 0);
	lv_obj_set_style_bg_opa(sb.tank_fill, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(sb.tank_fill, 1, 0);
	lv_obj_add_flag(sb.tank_fill, LV_OBJ_FLAG_HIDDEN);

	sb.drop = box(sb.tank);
	lv_obj_set_size(sb.drop, DROP_W, DROP_H);
	lv_obj_align(sb.drop, LV_ALIGN_CENTER, 0, -TANK_GAP / 2);
	lv_obj_set_user_data(sb.drop, (void *)(uintptr_t)COL_DIM);
	lv_obj_add_event_cb(sb.drop, drop_draw, LV_EVENT_DRAW_MAIN, NULL);

	lv_obj_set_size(sb.cass, CASS_W, CASS_H);
	lv_obj_add_flag(sb.cass, LV_OBJ_FLAG_HIDDEN);

	sb.cass_frame = box(sb.cass);
	lv_obj_set_size(sb.cass_frame, LV_PCT(100), CASS_H);
	lv_obj_set_style_border_width(sb.cass_frame, 2, 0);
	lv_obj_set_style_border_color(sb.cass_frame, lv_color_hex(COL_ON_SURFACE), 0);
	lv_obj_set_style_radius(sb.cass_frame, 3, 0);

	sb.cass_count = label(sb.cass, &font_small, COL_ON_SURFACE);
	lv_obj_align(sb.cass_count, LV_ALIGN_CENTER, 0, -1);

	// Indent between the two compartments, drawn over the bottom edge
	sb.cass_notch = box(sb.cass);
	lv_obj_set_size(sb.cass_notch, NOTCH_W, NOTCH_H);
	lv_obj_set_style_bg_color(sb.cass_notch, lv_color_hex(COL_SURFACE), 0);
	lv_obj_set_style_bg_opa(sb.cass_notch, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(sb.cass_notch, 2, 0);
	lv_obj_set_style_border_side(sb.cass_notch, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT, 0);
	lv_obj_set_style_border_color(sb.cass_notch, lv_color_hex(COL_ON_SURFACE), 0);
	lv_obj_align(sb.cass_notch, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_add_flag(sb.cass_notch, LV_OBJ_FLAG_HIDDEN);
}

static void text_build(lv_obj_t *scr)
{
	txt[SL_OVER] = line_label(scr, &font_label, COL_ON_SURFACE_VAR, Y_OVER);
	txt[SL_TITLE] = line_label(scr, &font_headline, COL_ON_SURFACE, Y_TITLE);
	txt[SL_BODY] = line_label(scr, &font_body, COL_ON_SURFACE, 0);
	txt[SL_DETAIL] = line_label(scr, &font_body, COL_ON_SURFACE_VAR, 0);
	icon = label(scr, &font_headline, COL_PRIMARY);
	lv_obj_move_to_index(icon, 0);
	lv_obj_set_pos(icon, 0, Y_TITLE);

	time_row = box(scr);
	lv_obj_set_size(time_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_pos(time_row, 0, Y_TITLE);
	lv_obj_set_flex_flow(time_row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(time_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	time_h = label(time_row, &font_headline, COL_PRIMARY);
	time_sep = label(time_row, &font_title, COL_DIM);
	time_m = label(time_row, &font_title, COL_DIM);
	lv_obj_add_flag(time_row, LV_OBJ_FLAG_HIDDEN);

	big_row = box(scr);
	lv_obj_set_size(big_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_pos(big_row, 0, Y_BIG);
	lv_obj_set_flex_flow(big_row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(big_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	big[0] = label(big_row, &font_display, COL_ON_SURFACE);
	big[1] = label(big_row, &font_display, COL_ON_SURFACE);
	unit = label(big_row, &font_body, COL_ON_SURFACE_VAR);
	lv_obj_set_style_margin_left(unit, 8, 0);
	// Line boxes are bottom aligned: move the unit onto the baseline of the large value
	lv_obj_set_style_translate_y(unit, font_body.base_line - font_display.base_line, 0);
	lv_obj_add_flag(big_row, LV_OBJ_FLAG_HIDDEN);

	big_tank = box(scr);
	lv_obj_set_size(big_tank, BIG_TANK_W, BIG_TANK_H);
	lv_obj_set_pos(big_tank, 0, Y_BIG);
	lv_obj_set_style_border_width(big_tank, 4, 0);
	lv_obj_set_style_border_color(big_tank, lv_color_hex(COL_ON_SURFACE), 0);
	lv_obj_set_style_radius(big_tank, BIG_TANK_RADIUS, 0);
	lv_obj_set_style_pad_top(big_tank, BIG_TANK_GAP, 0);
	lv_obj_add_flag(big_tank, LV_OBJ_FLAG_HIDDEN);
	big_tank_fill = box(big_tank);
	lv_obj_set_size(big_tank_fill, lv_pct(100), lv_pct(100));
	lv_obj_set_style_bg_color(big_tank_fill, lv_color_hex(COL_PRIMARY), 0);
	lv_obj_set_style_bg_opa(big_tank_fill, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(big_tank_fill, 4, 0);
	lv_obj_add_flag(big_tank_fill, LV_OBJ_FLAG_HIDDEN);
	big_tank_drop = box(big_tank);
	lv_obj_set_size(big_tank_drop, BIG_DROP_W, BIG_DROP_H);
	lv_obj_align(big_tank_drop, LV_ALIGN_CENTER, 0, -BIG_TANK_GAP / 2);
	lv_obj_set_user_data(big_tank_drop, (void *)(uintptr_t)COL_DIM);
	lv_obj_add_event_cb(big_tank_drop, drop_draw, LV_EVENT_DRAW_MAIN, NULL);
}

static void tag_build(struct tag_obj *t, lv_obj_t *parent, const lv_font_t *icon_font, uint32_t colour)
{
	t->box = box(parent);
	lv_obj_set_size(t->box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	flex_row(t->box, TAG_GAP, LV_FLEX_ALIGN_START);
	t->icon = label(t->box, icon_font, colour);
	t->text = label(t->box, &font_label, colour);
	lv_obj_add_flag(t->box, LV_OBJ_FLAG_HIDDEN);
}

static void tags_build(lv_obj_t *scr)
{
	tag_build(&meta, scr, &font_label, COL_ON_SURFACE_VAR);
	lv_obj_align(meta.box, LV_ALIGN_TOP_RIGHT, 0, Y_OVER);

	// Secondary value at the right end of the large value, on its baseline
	aside = label(scr, &font_label, COL_ON_SURFACE_VAR);
	lv_obj_align(aside, LV_ALIGN_TOP_RIGHT, 0,
		     Y_BIG + font_display.line_height - font_display.base_line - font_label.line_height +
		     font_label.base_line);
	lv_obj_add_flag(aside, LV_OBJ_FLAG_HIDDEN);

	chip_row = box(scr);
	lv_obj_set_size(chip_row, CONTENT_W, ROW_H);
	lv_obj_set_pos(chip_row, 0, 0);
	flex_row(chip_row, 8, LV_FLEX_ALIGN_START);
	for (int i = 0; i <= LAY_CHIPS; i++) {
		struct tag_obj *t = i < LAY_CHIPS ? &chip[i] : &chip_end;

		tag_build(t, i < LAY_CHIPS ? chip_row : scr, &font_body, COL_ON_SURFACE_VAR);
		lv_obj_set_style_border_width(t->box, 1, 0);
		lv_obj_set_style_border_color(t->box, lv_color_hex(COL_OUTLINE_VAR), 0);
		lv_obj_set_style_radius(t->box, 8, 0);
		lv_obj_set_style_pad_hor(t->box, 8, 0);
	}
	lv_obj_align(chip_end.box, LV_ALIGN_TOP_RIGHT, 0, 0);

	// Consumption pills: vertical stack on the right of the header
	cons_row = box(scr);
	lv_obj_set_size(cons_row, CONS_W, CONS_TOTAL_H);
	lv_obj_set_pos(cons_row, CONTENT_W - CONS_W, Y_OVER);
	lv_obj_set_flex_flow(cons_row, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(cons_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
	lv_obj_set_style_pad_row(cons_row, CONS_GAP, 0);
	for (int i = 0; i < 3; i++) {
		tag_build(&cons[i], cons_row, &font_caption, COL_ON_SURFACE_VAR);
		lv_obj_set_style_text_font(cons[i].text, &font_caption, 0);
		lv_obj_set_style_pad_column(cons[i].box, 2, 0);
		lv_obj_set_size(cons[i].box, CONS_W, CONS_PILL_H);
		lv_obj_set_style_bg_opa(cons[i].box, LV_OPA_COVER, 0);
		lv_obj_set_style_bg_color(cons[i].box, lv_color_hex(0xe6e6e6), 0);
		lv_obj_set_style_border_width(cons[i].box, 0, 0);
		lv_obj_set_style_radius(cons[i].box, 6, 0);
		lv_obj_set_style_pad_hor(cons[i].box, 5, 0);
		lv_obj_set_width(cons[i].icon, 12);
		lv_obj_set_style_text_align(cons[i].icon, LV_TEXT_ALIGN_CENTER, 0);
		lv_obj_set_flex_grow(cons[i].text, 1);
		lv_obj_set_style_text_align(cons[i].text, LV_TEXT_ALIGN_RIGHT, 0);
	}
	lv_obj_add_flag(cons_row, LV_OBJ_FLAG_HIDDEN);

	segs = box(scr);
	lv_obj_set_size(segs, CONTENT_W, ROW_H + 2);
	lv_obj_set_style_border_width(segs, 1, 0);
	lv_obj_set_style_border_color(segs, lv_color_hex(COL_OUTLINE), 0);
	lv_obj_set_style_radius(segs, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_pad_all(segs, 2, 0);
	lv_obj_set_flex_flow(segs, LV_FLEX_FLOW_ROW);
	for (int i = 0; i < LAY_SEGS; i++) {
		seg[i] = box(segs);
		lv_obj_set_height(seg[i], lv_pct(100));
		lv_obj_set_flex_grow(seg[i], 1);
		lv_obj_set_style_radius(seg[i], LV_RADIUS_CIRCLE, 0);
		seg_txt[i] = label(seg[i], &font_label, COL_ON_SURFACE_VAR);
		lv_obj_center(seg_txt[i]);
		seg_ic[i] = box(seg[i]);
		lv_obj_set_size(seg_ic[i], LANG_FLAG_W, LANG_FLAG_H);
		lv_obj_center(seg_ic[i]);
		lv_obj_add_event_cb(seg_ic[i], seg_flag_draw, LV_EVENT_DRAW_MAIN, (void *)(uintptr_t)i);
		lv_obj_add_flag(seg_ic[i], LV_OBJ_FLAG_HIDDEN);
	}
	lv_obj_add_flag(segs, LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_flag(chip_row, LV_OBJ_FLAG_HIDDEN);
}

static void progress_build(lv_obj_t *scr)
{
	wave = wave_create(scr);
	lv_obj_set_width(wave, CONTENT_W);
	lv_obj_set_pos(wave, 0, Y_WAVE);
	lv_obj_add_flag(wave, LV_OBJ_FLAG_HIDDEN);

	dots = box(scr);
	lv_obj_set_size(dots, CONTENT_W, DOTS_H);
	lv_obj_set_pos(dots, 0, Y_DOTS);
	lv_obj_add_event_cb(dots, dots_draw, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_add_flag(dots, LV_OBJ_FLAG_HIDDEN);
}

static void keybar_build(lv_obj_t *scr)
{
	keybar = box(scr);
	lv_obj_set_size(keybar, CONTENT_W, KEYBAR_H);
	lv_obj_align(keybar, LV_ALIGN_BOTTOM_MID, 0, 0);

	key_left = label(keybar, &font_title, COL_ON_SURFACE_VAR);
	lv_obj_align(key_left, LV_ALIGN_LEFT_MID, 0, 0);
	key_right = label(keybar, &font_title, COL_ON_SURFACE_VAR);
	lv_label_set_text(key_right, ICON_RIGHT);
	lv_obj_align(key_right, LV_ALIGN_RIGHT_MID, 0, 0);

	for (int i = 0; i < 2; i++) {
		btn[i] = box(keybar);
		lv_obj_set_size(btn[i], LV_SIZE_CONTENT, KEYBAR_H);
		lv_obj_set_style_min_width(btn[i], 112, 0);
		lv_obj_set_style_radius(btn[i], LV_RADIUS_CIRCLE, 0);
		lv_obj_set_style_border_color(btn[i], lv_color_hex(COL_OUTLINE), 0);
		lv_obj_set_style_pad_hor(btn[i], 24, 0);
		btn_txt[i] = label(btn[i], &font_title, COL_ON_PRIMARY);
		lv_obj_center(btn_txt[i]);
		lv_obj_add_flag(btn[i], LV_OBJ_FLAG_HIDDEN);
	}

	snack = box(keybar);
	lv_obj_set_size(snack, lv_pct(100), lv_pct(100));
	lv_obj_set_style_radius(snack, 6, 0);
	lv_obj_set_style_bg_opa(snack, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(snack, lv_color_hex(COL_INVERSE), 0);
	lv_obj_set_style_pad_hor(snack, 12, 0);
	snack_txt = label(snack, &font_body, COL_ON_INVERSE);
	lv_obj_set_width(snack_txt, lv_pct(100));
	lv_label_set_long_mode(snack_txt, LV_LABEL_LONG_DOT);
	lv_obj_align(snack_txt, LV_ALIGN_LEFT_MID, 0, 0);
	lv_obj_add_flag(snack, LV_OBJ_FLAG_HIDDEN);
}

static void qr_draw(lv_event_t *e)
{
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_draw_rect_dsc_t rd;

	lv_draw_rect_dsc_init(&rd);
	rd.bg_color = lv_color_hex(0x111111);
	rd.radius = 0;
	for (int y = 0; y < QR_SIZE; y++) {
		int x = 0;

		while (x < QR_SIZE) {
			int start;

			if (!qr_modules[y][x]) {
				x++;
				continue;
			}
			start = x;
			while (x < QR_SIZE && qr_modules[y][x])
				x++;
			lv_area_t a = {
				.x1 = QR_X + start * QR_SCALE,
				.y1 = QR_Y + y * QR_SCALE,
				.x2 = QR_X + x * QR_SCALE - 1,
				.y2 = QR_Y + (y + 1) * QR_SCALE - 1,
			};
			lv_draw_rect(layer, &rd, &a);
		}
	}
}

static lv_obj_t *qr_label(lv_obj_t *parent, const lv_font_t *font, uint32_t colour, int32_t y)
{
	lv_obj_t *l = label(parent, font, colour);

	lv_obj_set_width(l, LCD_H_RES);
	lv_obj_set_pos(l, 0, y);
	lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
	lv_label_set_text(l, "");
	return l;
}

static void qr_build(lv_obj_t *scr)
{
	qr_overlay = box(scr);
	lv_obj_set_size(qr_overlay, LCD_H_RES, LCD_V_RES);
	lv_obj_set_pos(qr_overlay, -PAD_LEFT, -PAD_TOP);
	lv_obj_set_style_bg_color(qr_overlay, lv_color_hex(0xffffff), 0);
	lv_obj_set_style_bg_opa(qr_overlay, LV_OPA_COVER, 0);
	lv_obj_add_event_cb(qr_overlay, qr_draw, LV_EVENT_DRAW_MAIN, NULL);
	qr_title = qr_label(qr_overlay, &font_label, COL_ON_SURFACE, QR_Y + QR_PIX + 20);
	qr_detail = qr_label(qr_overlay, &font_caption, COL_ON_SURFACE_VAR, QR_Y + QR_PIX + 40);
	qr_back = qr_label(qr_overlay, &font_caption, COL_ON_SURFACE_VAR, QR_Y + QR_PIX + 56);
	lv_obj_add_flag(qr_overlay, LV_OBJ_FLAG_HIDDEN);
}

void lay_qr(const uint8_t modules[QR_SIZE][QR_SIZE], const char *title, const char *detail)
{
	char back[48];

	f.qr = true;
	if (memcmp(qr_modules, modules, sizeof(qr_modules))) {
		memcpy(qr_modules, modules, sizeof(qr_modules));
		lv_obj_invalidate(qr_overlay);
	}
	set_text(qr_title, title ? title : "");
	set_text(qr_detail, detail ? detail : "");
	snprintf(back, sizeof(back), "<  %s", str(S_BACK));
	set_text(qr_back, back);
}

// Splash: the logo bitmap centred on the black box. Drawn as an image in the draw event: the LV_IMAGE
// widget is disabled in the firmware build (sdkconfig) and wave.c draws its masks the same way.
static void splash_draw(lv_event_t *e)
{
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_draw_image_dsc_t d;
	lv_area_t a;

	lv_draw_image_dsc_init(&d);
	d.src = &splash_logo;
	a.x1 = (LCD_H_RES - SPLASH_LOGO_W) / 2;
	a.y1 = (LCD_V_RES - SPLASH_LOGO_H) / 2;
	a.x2 = a.x1 + SPLASH_LOGO_W - 1;
	a.y2 = a.y1 + SPLASH_LOGO_H - 1;
	lv_draw_image(layer, &d, &a);
}

// Startup splash: full-screen black box, hidden until a splash frame shows it (lay_splash). Built last,
// so it covers the frame.
static void splash_build(lv_obj_t *scr)
{
	splash = box(scr);
	lv_obj_set_size(splash, LCD_H_RES, LCD_V_RES);
	lv_obj_set_pos(splash, -PAD_LEFT, -PAD_TOP);
	lv_obj_set_style_bg_color(splash, lv_color_hex(0x000000), 0);
	lv_obj_set_style_bg_opa(splash, LV_OPA_COVER, 0);
	lv_obj_add_event_cb(splash, splash_draw, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_add_flag(splash, LV_OBJ_FLAG_HIDDEN);
}

void lay_build(void)
{
	lv_obj_t *scr = lv_screen_active();

	lv_obj_set_style_bg_color(scr, lv_color_hex(COL_SURFACE), 0);
	lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
	lv_obj_set_style_text_color(scr, lv_color_hex(COL_ON_SURFACE), 0);
	lv_obj_set_style_pad_top(scr, PAD_TOP, 0);
	lv_obj_set_style_pad_bottom(scr, PAD_BOTTOM, 0);
	lv_obj_set_style_pad_left(scr, PAD_LEFT, 0);
	lv_obj_set_style_pad_right(scr, PAD_RIGHT, 0);
	lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

	// Built first: stays behind the status bar, text and labels
	bg_icon = box(scr);
	lv_obj_set_size(bg_icon, LCD_H_RES, LCD_V_RES);
	lv_obj_set_pos(bg_icon, -PAD_LEFT, -PAD_TOP);
	lv_obj_add_event_cb(bg_icon, bg_icon_draw, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_add_flag(bg_icon, LV_OBJ_FLAG_HIDDEN);

	status_bar_build(scr);
	text_build(scr);
	tags_build(scr);
	progress_build(scr);
	keybar_build(scr);
	qr_build(scr);
	splash_build(scr);
}

// ---- text formatting ----

void fmt_duration(char *buf, size_t len, unsigned s)
{
	unsigned min = (s + 30) / 60;

	if (min >= 60)
		snprintf(buf, len, str(S_DURATION_H), min / 60, min % 60);
	else
		snprintf(buf, len, str(S_DURATION_MIN), min);
}

void fmt_time(char *buf, size_t len, unsigned s)
{
	if (s >= 3600)
		snprintf(buf, len, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
	else
		snprintf(buf, len, "%u:%02u", s / 60, s % 60);
}

bool fmt_clock(char *buf, size_t len, time_t t)
{
	struct tm tm;

	if (!wallclock_local(t, &tm))
		return false;
	snprintf(buf, len, "%02d:%02d", tm.tm_hour, tm.tm_min);
	return true;
}

bool fmt_ready(char *buf, size_t len, unsigned s)
{
	return fmt_clock(buf, len, wallclock_finish(s));
}

const char *cycle_icon(uint8_t id)
{
	static const char *const icons[CYC_COUNT] = {
		[CYC_DAILY] = ICON_CYC_DAILY, [CYC_EXPRESS] = ICON_CYC_EXPRESS, [CYC_GLASS] = ICON_CYC_GLASS,
		[CYC_ECO] = ICON_CYC_ECO, [CYC_INTENSIVE] = ICON_CYC_INTENSIVE, [CYC_FRUIT] = ICON_CYC_FRUIT,
		[CYC_MAINTENANCE] = ICON_CYC_MAINTENANCE, [CYC_FLUSH] = ICON_CYC_FLUSH, [CYC_CUSTOM] = ICON_CYC_CUSTOM,
		[CYC_EFFICIENT] = ICON_CYC_EFFICIENT, [CYC_PRE_RINSE] = ICON_CYC_PRERINSE,
		[CYC_DELICATE] = ICON_CYC_DELICATE, [CYC_SANITIZE] = ICON_CYC_SANITIZE,
	};

	return id < CYC_COUNT ? icons[id] : NULL;
}

const char *cycle_title(const struct cycle_sel *sel)
{
	static char buf[32];

	if (sel->id != CYC_CUSTOM)
		return cycle_name(sel->id);
	snprintf(buf, sizeof(buf), str(S_CUSTOM_TITLE), sel->minutes, sel->temp_c);
	return buf;
}

void cycle_chips(const struct cycle_sel *sel, time_t start)
{
	unsigned wait_s = start > time(NULL) ? start - time(NULL) : 0;
	char buf[16];
	uint8_t t = cycle_max_temp(sel);

	fmt_duration(buf, sizeof(buf), cycle_duration_s(sel));
	lay_chip(ICON_CLOCK, "%s", buf);
	if (t)
		lay_chip(ICON_TEMP, str(S_TEMP_C), t);
	else
		lay_chip(ICON_TEMP, "%s", str(S_NO_HEATING));
	if (fmt_ready(buf, sizeof(buf), wait_s + cycle_duration_s(sel)))
		lay_chip_end(ICON_FINISH, "%s", buf);
}

// Under the chips: estimated fill water, energy and cost of the cycle, each toggled in the web settings.
// Cost only appears when an energy or detergent unit price is set (0.0001 euro units), and show_cost is on.
void cycle_estimate(const struct cycle_sel *sel)
{
	uint16_t ml = cycle_water_ml(sel), wh = cycle_energy_wh(sel);
	unsigned tenths;
	uint32_t cents = 0;
	bool water = ml && settings_get(SET_SHOW_WATER);
	bool energy = wh && settings_get(SET_SHOW_ENERGY);
	bool cost = false;

	f.compact = true;
	f.has_cons = false;
	for (int i = 0; i < 3; i++) {
		f.cons_icon[i] = NULL;
		f.cons_text[i][0] = 0;
	}
	if (wh && settings_get(SET_SHOW_COST)) {
		uint32_t peak = settings_get(SET_ENERGY_PRICE), off = settings_get(SET_ENERGY_OFFPEAK_PRICE);
		uint32_t dprice = settings_get(SET_DETERGENT_PRICE);
		uint32_t eprice = tariff_state_energy_price_e4(time(NULL));

		if (peak || off || dprice) {
			cents = cycle_cost_cents(sel, eprice, dprice);
			cost = true;
		}
	}
	if (!water && !energy && !cost)
		return;
	if (water) {
		tenths = (ml + 50u) / 100u;
		f.cons_icon[0] = ICON_DROP;
		snprintf(f.cons_text[0], sizeof(f.cons_text[0]), "%u.%u L", tenths / 10u, tenths % 10u);
	}
	if (energy) {
		f.cons_icon[1] = ICON_CYC_EXPRESS; // fa-bolt
		snprintf(f.cons_text[1], sizeof(f.cons_text[1]), "%u.%02u kWh", wh / 1000u, (wh % 1000u) / 10u);
	}
	if (cost) {
		f.cons_icon[2] = ICON_MONEY;
		snprintf(f.cons_text[2], sizeof(f.cons_text[2]), "€%u.%02u", (unsigned)(cents / 100u), (unsigned)(cents % 100u));
	}
	f.has_cons = f.cons_text[0][0] || f.cons_text[1][0] || f.cons_text[2][0];
}
