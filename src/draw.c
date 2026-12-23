/**
  draw.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  Painting the widget with cairo and Pango, the same face as the Windows version: one block
  per computer with the name and the plan, a bar for the 5-hour session, one for the week and
  one for each model with a weekly limit of its own, a line saying how fresh the numbers are,
  and a two-ring gauge (the week outside, the session inside). The window is transparent, so
  the rounded panel blends with whatever is behind it when the desktop has a compositor.
**/

#include "faro.h"

#include <math.h>
#include <pango/pangocairo.h>

/* layout, in pixels at scale 1 */
#define W_WIDTH    460.0
#define PAD_X      14.0
#define HEAD_H     30.0
#define BLOCK_H    78.0
#define ROW_H      19.0
#define BLOCK_GAP  10.0
#define BAR_W      110.0
#define RING       76.0
#define BTN        24.0

int gHover = HIT_NONE;
static double gBtnX[HIT_COUNT];        /* where the header buttons and the pings' badge were last painted */
static double gBadgeW;                  /* the width of the badge */
static char gStatus[200];               /* a line under the header: an update under way */

/* The colours of each theme: dark (Night, Ocean, Retro dark, High contrast black) and light (Paper, Sand,
 * Retro light, High contrast white). The green, amber and red of the light ones are darker, so they read
 * on a light background. The two Retro themes are drawn like an old handheld's screen: hard pixels, no
 * smoothing, a monospaced font, square corners, a framed panel, and bars and rings made of blocks. The two
 * High contrast themes are solid black or white, with every text at full strength and colours bright
 * enough to stand out on them. */
typedef struct { guint32 back, text, dim, track, green, amber, red, hover; int pixel; } Theme;

static const Theme THEMES[THEME_COUNT] = {
	{ 0xDE181A20, 0xFFE8EAED, 0xFFAEB4BF, 0xFF3A3F4A, 0xFF5CC98A, 0xFFF2B84B, 0xFFFF6B6B, 0x30FFFFFF, 0 },   /* Night */
	{ 0xE60F1E2E, 0xFFE6F0FA, 0xFF9FB3C8, 0xFF2A3F55, 0xFF4FD1A5, 0xFFF5C04A, 0xFFFF7A7A, 0x30FFFFFF, 0 },   /* Ocean */
	{ 0xF2FAFAF7, 0xFF1F2328, 0xFF5F6670, 0xFFDADDE2, 0xFF2E9E62, 0xFFB57B06, 0xFFD64545, 0x18000000, 0 },   /* Paper */
	{ 0xF2F4EBDD, 0xFF3A2E22, 0xFF7A6A58, 0xFFE0D3BF, 0xFF3C8F5A, 0xFFAD6F0C, 0xFFC44536, 0x18000000, 0 },   /* Sand */
	{ 0xFF0E1A12, 0xFFB8F0A0, 0xFF6E9E62, 0xFF24402A, 0xFF7EE070, 0xFFF0C850, 0xFFF06048, 0x3058F070, 1 },   /* Retro dark: tinted by the highlight colour, blue unless another is chosen */
	{ 0xFFF8F8F0, 0xFF282830, 0xFF686878, 0xFFD8D8D0, 0xFF30A048, 0xFFD08818, 0xFFD83830, 0x20282830, 1 },   /* Retro light */
	{ 0xFF000000, 0xFFFFFFFF, 0xFFE0E0E0, 0xFF5C5C5C, 0xFF3CFF78, 0xFFFFD600, 0xFFFF5A5A, 0x50FFFFFF, 0 },   /* High contrast black */
	{ 0xFFFFFFFF, 0xFF000000, 0xFF242424, 0xFFA8A8A8, 0xFF006B2C, 0xFF8A5800, 0xFFB0001E, 0x30000000, 0 },   /* High contrast white */
};

/* The colour sets chosen in Settings (gPalette; 0: the theme's own): low, middle and high use,
 * each for a dark and for a light background. Retro dark takes its tint from the low colour, and
 * uses Blue, yellow, red unless another set is chosen. */
enum { TINT_GREEN, TINT_BLUE, TINT_CYAN, TINT_TEAL, TINT_PURPLE };
typedef struct { guint32 low[2], mid[2], high[2]; int tint; } Palette;

static const Palette PALETTES[PALETTE_COUNT] = {
	{ { 0, 0 }, { 0, 0 }, { 0, 0 }, TINT_BLUE },                                                       /* the theme's */
	{ { 0xFF5CC98A, 0xFF2E9E62 }, { 0xFFF2B84B, 0xFFB57B06 }, { 0xFFFF6B6B, 0xFFD64545 }, TINT_GREEN },    /* green, yellow, red */
	{ { 0xFF5AA8FF, 0xFF2F6FD0 }, { 0xFFF2B84B, 0xFFB57B06 }, { 0xFFFF6B6B, 0xFFD64545 }, TINT_BLUE },     /* blue, yellow, red */
	{ { 0xFF5AA8FF, 0xFF2F6FD0 }, { 0xFFFF9040, 0xFFD06010 }, { 0xFFFF6B6B, 0xFFD64545 }, TINT_BLUE },     /* blue, orange, red */
	{ { 0xFF5AD8F0, 0xFF1A8CAA }, { 0xFFF2D04B, 0xFFA88A06 }, { 0xFFF070D0, 0xFFB03090 }, TINT_CYAN },     /* cyan, yellow, magenta */
	{ { 0xFF3CC8B0, 0xFF16907E }, { 0xFFFF9040, 0xFFD06010 }, { 0xFFFF7EB6, 0xFFC8407E }, TINT_TEAL },     /* teal, orange, pink */
	{ { 0xFFB48CFF, 0xFF7A4CC8 }, { 0xFFFF9040, 0xFFD06010 }, { 0xFFFF6B6B, 0xFFD64545 }, TINT_PURPLE },   /* purple, orange, red */
};

/* Retro dark in each tint: back, text, dim, track. */
static const guint32 TINTS[][4] = {
	{ 0xFF0E1A12, 0xFFB8F0A0, 0xFF6E9E62, 0xFF24402A },   /* green */
	{ 0xFF0C1428, 0xFFB0D4FF, 0xFF6C8CC0, 0xFF1E2E50 },   /* blue */
	{ 0xFF0A1A20, 0xFFA8ECF8, 0xFF5E9EAE, 0xFF1A3A44 },   /* cyan */
	{ 0xFF0A1A18, 0xFFA0F0E0, 0xFF5EA096, 0xFF1A3C38 },   /* teal */
	{ 0xFF160E24, 0xFFD8C4FF, 0xFF8C78B8, 0xFF30244A },   /* purple */
};

static gboolean gFaded;                 /* the block of a computer that is switched off is being drawn */

/* The theme as drawn now: its own colours, with the colour set and the tint chosen in Settings. */
static const Theme* th(void)
{
	static Theme now;
	int t = gCfg.theme >= 0 && gCfg.theme < THEME_COUNT ? gCfg.theme : 0, pal = gCfg.palette > 0 && gCfg.palette < PALETTE_COUNT ? gCfg.palette : 0;
	guint32 b;
	int light;

	now = THEMES[t];
	b = now.back;
	light = ((b >> 16) & 255) + ((b >> 8) & 255) + (b & 255) > 384;
	if (pal == 0 && t == THEME_RETRO_DARK) pal = 2;
	if (pal > 0)
	{
		now.green = PALETTES[pal].low[light];
		now.amber = PALETTES[pal].mid[light];
		now.red = PALETTES[pal].high[light];
		now.hover = (now.green & 0x00FFFFFF) | (light ? 0x28000000 : 0x30000000);
	}
	if (t == THEME_RETRO_DARK)
	{
		const guint32* c = TINTS[PALETTES[pal].tint];
		now.back = c[0]; now.text = c[1]; now.dim = c[2]; now.track = c[3];
	}
	/* every colour is then the theme's grey, at part of its strength */
	if (gFaded) now.text = now.dim = now.green = now.amber = now.red = (now.dim & 0x00FFFFFF) | 0x90000000;
	return &now;
}

#define PIXEL       (th()->pixel)
#define MONO_SHRINK 0.86            /* the monospaced font is wider: a little smaller, so the lines fit */

/* The panel's colour: the theme's, at the opacity chosen in Settings (0: the theme's own). */
static guint32 backColour(void)
{
	guint32 c = th()->back;
	return gCfg.opacity > 0 ? (c & 0x00FFFFFF) | ((guint32)(gCfg.opacity * 255 / 100) << 24) : c;
}

static void colour(cairo_t* cr, guint32 argb)
{
	cairo_set_source_rgba(cr, ((argb >> 16) & 255) / 255.0, ((argb >> 8) & 255) / 255.0, (argb & 255) / 255.0,
	                      (argb >> 24) / 255.0);
}

static guint32 colourFor(double p) { return p >= 80 ? th()->red : p >= 50 ? th()->amber : th()->green; }

/* A filled rectangle on whole device pixels. */
static void fillRect(cairo_t* cr, double x, double y, double w, double h, guint32 c)
{
	double x0 = x, y0 = y, x1 = x + w, y1 = y + h;

	cairo_user_to_device(cr, &x0, &y0);
	cairo_user_to_device(cr, &x1, &y1);
	x0 = round(x0); y0 = round(y0); x1 = round(x1); y1 = round(y1);
	cairo_device_to_user(cr, &x0, &y0);
	cairo_device_to_user(cr, &x1, &y1);
	cairo_rectangle(cr, x0, y0, x1 - x0, y1 - y0);
	colour(cr, c);
	cairo_fill(cr);
}

/* A filled rectangle with round corners of radius r (square in the Retro themes). */
static void roundRect(cairo_t* cr, double x, double y, double w, double h, double r, guint32 c)
{
	if (PIXEL) { fillRect(cr, x, y, w, h, c); return; }
	if (r > h / 2) r = h / 2;
	if (r > w / 2) r = w / 2;
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
	cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
	cairo_close_path(cr);
	colour(cr, c);
	cairo_fill(cr);
}

/* One line of text in a box, cut with an ellipsis, vertically centred. Returns its width. */
static double text(cairo_t* cr, const char* t, double x, double y, double w, double h, double size, gboolean bold,
                   guint32 c, PangoAlignment align)
{
	PangoLayout* l;
	PangoFontDescription* f;
	int pw, ph;

	if (!t || !*t) return 0;
	l = pango_cairo_create_layout(cr);
	if (PIXEL)
	{
		/* hard pixels: no smoothing, in a monospaced font */
		cairo_font_options_t* o = cairo_font_options_create();
		cairo_font_options_set_antialias(o, CAIRO_ANTIALIAS_NONE);
		cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_FULL);
		pango_cairo_context_set_font_options(pango_layout_get_context(l), o);
		pango_layout_context_changed(l);
		cairo_font_options_destroy(o);
		size *= MONO_SHRINK;
		f = pango_font_description_from_string(gCfg.lang == LANG_JP ? "Noto Sans Mono CJK JP, Monospace" : "Monospace");
	}
	else f = pango_font_description_from_string(gCfg.lang == LANG_JP ? "Noto Sans CJK JP, Sans" : "Sans");
	pango_font_description_set_absolute_size(f, size * PANGO_SCALE);
	pango_font_description_set_weight(f, bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
	pango_layout_set_font_description(l, f);
	pango_layout_set_text(l, t, -1);
	if (w > 0)
	{
		pango_layout_set_width(l, (int)(w * PANGO_SCALE));
		pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
		pango_layout_set_alignment(l, align);
	}
	pango_layout_get_pixel_size(l, &pw, &ph);
	colour(cr, c);
	cairo_move_to(cr, x, y + (h - ph) / 2);
	pango_cairo_show_layout(cr, l);
	pango_font_description_free(f);
	g_object_unref(l);
	return pw;
}

static double textWidth(cairo_t* cr, const char* t, double size, gboolean bold)
{
	cairo_save(cr);
	cairo_set_source_rgba(cr, 0, 0, 0, 0);
	double w = text(cr, t, -10000, -10000, 0, 20, size, bold, 0, PANGO_ALIGN_LEFT);
	cairo_restore(cr);
	return w;
}

/* A ring around (cx, cy): the grey track, and the arc of the percentage from the top, clockwise. */
static void ring(cairo_t* cr, double cx, double cy, double radius, double width, gboolean has, double pct)
{
	double r = radius - width / 2;

	cairo_set_line_width(cr, width);
	if (PIXEL)
	{
		/* 24 blocks of 15 degrees, as many lit as the percentage reaches */
		int lit = has && pct > 0 ? (int)ceil(MIN(pct, 100) * 24 / 100) : 0;
		for (int k = 0; k < 24; k++)
		{
			double a = -G_PI / 2 + (k * 15 + 1.5) * G_PI / 180;
			cairo_new_sub_path(cr);
			cairo_arc(cr, cx, cy, r, a, a + 12 * G_PI / 180);
			colour(cr, k < lit ? colourFor(pct) : th()->track);
			cairo_stroke(cr);
		}
		return;
	}
	cairo_new_sub_path(cr);
	cairo_arc(cr, cx, cy, r, 0, 2 * G_PI);
	colour(cr, th()->track);
	cairo_stroke(cr);
	if (!has || pct <= 0) return;
	pct = MIN(pct, 99.99);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_new_sub_path(cr);
	cairo_arc(cr, cx, cy, r, -G_PI / 2, -G_PI / 2 + 2 * G_PI * pct / 100);
	colour(cr, colourFor(pct));
	cairo_stroke(cr);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
}

/* One bar row: a label, the bar, and "NN %   resets ...". */
static void barRow(cairo_t* cr, double y, double labelW, const char* label, gboolean has, double pct, gint64 reset,
                   gboolean weekly)
{
	char right[96], when[64];
	double bx = PAD_X + labelW + 8, v = has ? CLAMP(pct, 0, 100) : 0;

	text(cr, label, PAD_X, y, labelW, 18, 11, FALSE, th()->dim, PANGO_ALIGN_LEFT);
	if (PIXEL)
	{
		/* 11 blocks of 10 px, as many lit as the percentage reaches */
		int lit = v > 0 ? (int)ceil(v * 11 / 100) : 0;
		for (int k = 0; k < 11; k++) fillRect(cr, bx + k * 10, y + 4, 8, 10, k < lit ? colourFor(v) : th()->track);
	}
	else
	{
		roundRect(cr, bx, y + 5.5, BAR_W, 7, 3.5, th()->track);
		if (v > 0) roundRect(cr, bx, y + 5.5, BAR_W * v / 100, 7, 3.5, colourFor(v));
	}
	formatReset(reset, weekly, when, sizeof when);
	if (has) g_snprintf(right, sizeof right, "%.0f %%   %s", pct, when);
	else g_strlcpy(right, T(weekly ? S_NO_DATA : S_NO_SESSION), sizeof right);
	text(cr, right, bx + BAR_W + 8, y, W_WIDTH - PAD_X - RING - 12 - (bx + BAR_W + 8), 18, 11, FALSE, th()->text,
	     PANGO_ALIGN_LEFT);
}

static double blockHeight(int i) { return BLOCK_H + ROW_H * gUse[i].last.nModels; }

static void block(cairo_t* cr, int i, double y)
{
	const Source* s = &gSrc[i];
	const ProbeResult* u = &gUse[i].last;
	char line[320];
	double nameW, labelW, rowY, cx = W_WIDTH - PAD_X - RING / 2, cy = y + blockHeight(i) / 2;
	int sev;

	gFaded = gUse[i].off;
	nameW = MIN(textWidth(cr, s->name, 12, TRUE), 220);
	text(cr, s->name, PAD_X, y, nameW + 2, 20, 12, TRUE, th()->text, PANGO_ALIGN_LEFT);
	if (u->plan[0]) text(cr, u->plan, PAD_X + nameW + 8, y, 160, 20, 11, FALSE, th()->dim, PANGO_ALIGN_LEFT);

	/* the labels share one width: the widest of them */
	labelW = MAX(textWidth(cr, T(S_ROW_SESSION), 11, FALSE), textWidth(cr, T(S_ROW_WEEK), 11, FALSE));
	for (int k = 0; k < u->nModels; k++) labelW = MAX(labelW, textWidth(cr, u->model[k].name, 11, FALSE));
	labelW = labelW < 64 ? 64 : labelW > 110 ? 110 : labelW + 2;
	barRow(cr, y + 21, labelW, T(S_ROW_SESSION), u->hasS5h, u->s5h, u->s5hReset, FALSE);
	barRow(cr, y + 21 + ROW_H, labelW, T(S_ROW_WEEK), u->hasWeek, u->week, u->weekReset, TRUE);
	rowY = y + 21 + 2 * ROW_H;
	for (int k = 0; k < u->nModels; k++, rowY += ROW_H)
		barRow(cr, rowY, labelW, u->model[k].name, TRUE, u->model[k].pct, u->model[k].reset, TRUE);

	sev = sourceStatus(i, line, sizeof line);
	text(cr, line, PAD_X, rowY + 1, W_WIDTH - 2 * PAD_X - RING - 8, 16, 10, FALSE,
	     sev == 2 ? th()->red : sev == 1 ? th()->amber : th()->dim, PANGO_ALIGN_LEFT);

	ring(cr, cx, cy, RING / 2 - 1, 9, u->hasWeek, u->week);
	ring(cr, cx, cy, RING / 2 - 13, 8, u->hasS5h, u->s5h);
	if (u->hasS5h) g_snprintf(line, sizeof line, "%.0f%%", u->s5h);
	else g_strlcpy(line, "\xE2\x80\x94", sizeof line);
	text(cr, line, cx - 25, cy - 9, 50, 18, 10, TRUE, th()->text, PANGO_ALIGN_CENTER);
	gFaded = FALSE;
}

/* The header buttons are drawn as lines, so they look the same with any icon theme. */
static void glyph(cairo_t* cr, int which, double x, double y, guint32 c)
{
	double cx = x + BTN / 2, cy = y + BTN / 2;

	colour(cr, c);
	cairo_set_line_width(cr, 1.6);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	switch (which)
	{
	case HIT_REFRESH:
		cairo_new_sub_path(cr);
		cairo_arc(cr, cx, cy, 6, -G_PI / 3, 1.5 * G_PI);
		cairo_stroke(cr);
		cairo_move_to(cr, cx + 3, cy - 9);
		cairo_line_to(cr, cx + 4, cy - 5);
		cairo_line_to(cr, cx + 0, cy - 4);
		cairo_stroke(cr);
		break;
	case HIT_SETTINGS:
		for (int k = 0; k < 8; k++)
		{
			double a = k * G_PI / 4;
			cairo_move_to(cr, cx + 5 * cos(a), cy + 5 * sin(a));
			cairo_line_to(cr, cx + 7.5 * cos(a), cy + 7.5 * sin(a));
		}
		cairo_stroke(cr);
		cairo_new_sub_path(cr);
		cairo_arc(cr, cx, cy, 4.5, 0, 2 * G_PI);
		cairo_stroke(cr);
		break;
	case HIT_HIDE:
		cairo_move_to(cr, cx - 6, cy);
		cairo_line_to(cr, cx + 6, cy);
		cairo_stroke(cr);
		break;
	case HIT_CLOSE:
		cairo_move_to(cr, cx - 5.5, cy - 5.5);
		cairo_line_to(cr, cx + 5.5, cy + 5.5);
		cairo_move_to(cr, cx + 5.5, cy - 5.5);
		cairo_line_to(cr, cx - 5.5, cy + 5.5);
		cairo_stroke(cr);
		break;
	}
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
}

static void header(cairo_t* cr)
{
	double x = W_WIDTH - PAD_X - 4 * BTN, titleW, bx;
	char* badge = pingBadge();
	gboolean on = gPing.enabled && gPing.n && gPing.days;

	/* the session pings' badge, just before the buttons: a dot (lit when they are on) and the
	 * time of the next one */
	gBadgeW = textWidth(cr, badge, 10, FALSE) + 22;
	bx = gBtnX[HIT_PINGS] = x - gBadgeW - 6;
	if (gHover == HIT_PINGS) roundRect(cr, bx, 6, gBadgeW, BTN, 5, th()->hover);
	roundRect(cr, bx + 6, 14, 8, 8, 4, on ? th()->green : th()->track);
	text(cr, badge, bx + 18, 8, gBadgeW - 18, 20, 10, FALSE, on ? th()->text : th()->dim, PANGO_ALIGN_LEFT);
	g_free(badge);

	titleW = text(cr, T(S_WINDOW_TITLE), PAD_X, 8, 120, 20, 14, TRUE, th()->text, PANGO_ALIGN_LEFT);
	text(cr, T(S_RING_LEGEND), PAD_X + titleW + 10, 8, bx - PAD_X - titleW - 14, 20, 10, FALSE, th()->dim, PANGO_ALIGN_LEFT);
	for (int i = HIT_REFRESH; i < HIT_PINGS; i++, x += BTN)
	{
		gBtnX[i] = x;
		if (gHover == i) roundRect(cr, x, 6, BTN, BTN, 5, th()->hover);
		glyph(cr, i, x, 6, i == HIT_CLOSE && gHover == i ? th()->red : th()->dim);
	}
}

void setStatusText(const char* s)
{
	g_strlcpy(gStatus, s ? s : "", sizeof gStatus);
	relayout();
}

double widgetWidth(void) { return W_WIDTH; }

double widgetHeight(void)
{
	double h = HEAD_H + 6 + (gStatus[0] ? 20 : 0);

	if (gSrcCount == 0) return h + 30;
	for (int i = 0; i < gSrcCount; i++) h += blockHeight(i) + BLOCK_GAP;
	return h - BLOCK_GAP + 12;
}

void drawWidget(cairo_t* cr)
{
	double y = HEAD_H + 6;

	cairo_save(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_rgba(cr, 0, 0, 0, 0);
	cairo_paint(cr);
	cairo_restore(cr);
	cairo_save(cr);
	cairo_set_antialias(cr, PIXEL ? CAIRO_ANTIALIAS_NONE : CAIRO_ANTIALIAS_DEFAULT);
	roundRect(cr, 0, 0, W_WIDTH, widgetHeight(), 12, backColour());
	if (PIXEL)
	{
		/* the frame of an old dialog box: a thick line, and a thin one inside it */
		double h = widgetHeight();
		guint32 a = (backColour() & 0xFF000000) | (th()->text & 0x00FFFFFF);
		fillRect(cr, 2, 2, W_WIDTH - 4, 3, a);
		fillRect(cr, 2, h - 5, W_WIDTH - 4, 3, a);
		fillRect(cr, 2, 2, 3, h - 4, a);
		fillRect(cr, W_WIDTH - 5, 2, 3, h - 4, a);
		a = (backColour() & 0xFF000000) | (th()->dim & 0x00FFFFFF);
		fillRect(cr, 7, 7, W_WIDTH - 14, 1, a);
		fillRect(cr, 7, h - 8, W_WIDTH - 14, 1, a);
		fillRect(cr, 7, 7, 1, h - 14, a);
		fillRect(cr, W_WIDTH - 8, 7, 1, h - 14, a);
	}
	header(cr);
	if (gStatus[0])
	{
		text(cr, gStatus, PAD_X, y - 4, W_WIDTH - 2 * PAD_X, 18, 10, FALSE, th()->amber, PANGO_ALIGN_LEFT);
		y += 20;
	}
	if (gSrcCount == 0) text(cr, T(S_EMPTY), PAD_X, y, W_WIDTH - 2 * PAD_X, 22, 11, FALSE, th()->dim, PANGO_ALIGN_LEFT);
	for (int i = 0; i < gSrcCount; y += blockHeight(i) + BLOCK_GAP, i++) block(cr, i, y);
	cairo_restore(cr);
}

int hitTest(double x, double y)
{
	if (y < 6 || y > 6 + BTN) return HIT_NONE;
	for (int i = HIT_REFRESH; i < HIT_PINGS; i++)
		if (gBtnX[i] > 0 && x >= gBtnX[i] && x < gBtnX[i] + BTN) return i;
	if (gBtnX[HIT_PINGS] > 0 && x >= gBtnX[HIT_PINGS] && x < gBtnX[HIT_PINGS] + gBadgeW) return HIT_PINGS;
	return HIT_NONE;
}

/* The widget as a PNG, for the user guide: drawn off screen, without the hover marks. */
gboolean drawWidgetToPng(const char* path, double scale)
{
	cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)ceil(W_WIDTH * scale),
	                                                (int)ceil(widgetHeight() * scale));
	cairo_t* cr = cairo_create(s);
	gboolean ok;

	gHover = HIT_NONE;
	cairo_scale(cr, scale, scale);
	drawWidget(cr);
	cairo_destroy(cr);
	ok = cairo_surface_write_to_png(s, path) == CAIRO_STATUS_SUCCESS;
	cairo_surface_destroy(s);
	return ok;
}
