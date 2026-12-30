/**
  ping_ui.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  The Session pings window: the days, the working hours and the times of the pings, and a
  24-hour clock that draws what they do. Around the clock runs the working day (green), and
  inside it the 5-hour windows of a day, each in its own colour, bright where it covers the
  working hours. The dots are the pings and can be dragged; so can the ends of the green band.
  Nothing is kept until OK, which also writes the crontab.
**/

#include "faro.h"

#include <math.h>

/* The colours of the windows opened by pings, in turn, and the rest of the clock. */
static const guint32 WIN_COLOURS[4] = { 0x3B82F6, 0x8B5CF6, 0x14B8A6, 0xF59E0B };
#define C_OWN  0x9CA3AF                 /* a window opened by the user's own first message */
#define C_WORK 0x22A55B
#define C_FACE 0xF3F5F8
#define C_TICK 0xB8C0CC
#define C_NOW  0xE5484D
/* the texts on the clock: its face is light in every theme, so they do not take the theme's colour */
static const GdkRGBA INK = { 0.12f, 0.14f, 0.16f, 1 }, INK_DIM = { 0.35f, 0.38f, 0.42f, 1 };

static struct {
	GtkWindow* win;
	GtkWidget *on, *clock, *day[7], *from, *to, *list, *time, *add, *remove, *suggest, *status;
	PingPlan edit;                      /* what the window shows; gPing only changes on OK */
	int sel;                            /* the selected ping */
	int drag;                           /* what the mouse holds: 0 nothing, 1 a ping, 2 the start, 3 the end of the hours */
	double dragX, dragY;
	gboolean filling;                   /* the window is setting its own controls: no feedback */
	guint minute;                       /* the timer that moves the hand of the clock */
} P;

/* ------------------------------------------------------------------ small helpers */

static void hhmm(int m, char* out, int cap)
{
	if (m != DAY_MIN) m = ((m % DAY_MIN) + DAY_MIN) % DAY_MIN;
	g_snprintf(out, cap, "%02d:%02d", m / 60, m % 60);
}

static void duration(int min, char* out, int cap)
{
	char* t = min % 60 ? TR(S_DUR_HM, min / 60, min % 60) : TR(S_DUR_H, min / 60);
	g_strlcpy(out, t, cap);
	g_free(t);
}

/* The colour of a window, by the order of the windows the pings open. */
static guint32 windowColour(const PingWindow* w, int k)
{
	int nth = 0;

	if (w[k].ping < 0) return C_OWN;
	for (int j = 0; j < k; j++) if (w[j].ping >= 0) nth++;
	return WIN_COLOURS[nth % 4];
}

static void rgb(cairo_t* cr, guint32 c, double alpha)
{
	cairo_set_source_rgba(cr, ((c >> 16) & 0xFF) / 255.0, ((c >> 8) & 0xFF) / 255.0, (c & 0xFF) / 255.0, alpha);
}

static GtkWidget* heading(const char* text)
{
	GtkWidget* l = label(text, TRUE, FALSE);
	gtk_label_set_wrap(GTK_LABEL(l), FALSE);
	return l;
}

/* ------------------------------------------------------------------ time boxes */

static gboolean timeOutput(GtkSpinButton* s, gpointer data)
{
	char t[8];

	(void)data;
	hhmm((int)gtk_spin_button_get_value(s), t, sizeof t);
	/* the text goes to the entry inside: GTK 4.14 drops it when set on the spin button itself
	 * while it is showing a value */
	gtk_editable_set_text(gtk_editable_get_delegate(GTK_EDITABLE(s)), t);
	return TRUE;
}

static int timeInput(GtkSpinButton* s, double* value, gpointer data)
{
	int h, m;

	(void)data;
	if (sscanf(gtk_editable_get_text(GTK_EDITABLE(s)), "%d:%d", &h, &m) != 2 || h < 0 || h > 24 || m < 0 || m > 59)
		return GTK_INPUT_ERROR;
	*value = h * 60 + m;
	return TRUE;
}

static GtkWidget* timeBox(int lo, int hi, int step)
{
	GtkWidget* s = gtk_spin_button_new_with_range(lo, hi, step);

	gtk_spin_button_set_wrap(GTK_SPIN_BUTTON(s), TRUE);
	gtk_editable_set_width_chars(GTK_EDITABLE(s), 5);
	g_signal_connect(s, "output", G_CALLBACK(timeOutput), NULL);
	g_signal_connect(s, "input", G_CALLBACK(timeInput), NULL);
	return s;
}

static void setTime(GtkWidget* s, int m)
{
	P.filling = TRUE;
	gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), m);
	P.filling = FALSE;
}

/* ------------------------------------------------------------------ the state shown */

static GtkWidget* listRow(int k, const PingWindow* win, const int* opens)
{
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *l;
	char at[8], a[8], b[8], dur[32], *line, *mark;
	guint32 c = opens[k] >= 0 ? windowColour(win, opens[k]) : C_OWN;

	setMargins(row, 8, 5, 5);
	mark = g_strdup_printf("<span foreground=\"#%06X\">■</span>", c);
	l = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(l), mark);
	g_free(mark);
	gtk_box_append(GTK_BOX(row), l);
	hhmm(P.edit.at[k], at, sizeof at);
	l = gtk_label_new(at);
	gtk_widget_add_css_class(l, "heading");
	gtk_box_append(GTK_BOX(row), l);
	if (opens[k] >= 0)
	{
		hhmm(win[opens[k]].start, a, sizeof a);
		hhmm(win[opens[k]].end, b, sizeof b);
		duration(win[opens[k]].work, dur, sizeof dur);
		line = TR(S_PING_ITEM, a, b, dur);
	}
	else line = g_strdup(T(S_PING_IDLE));
	l = gtk_label_new(line);
	g_free(line);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
	if (opens[k] < 0) gtk_widget_add_css_class(l, "dim-label");
	gtk_box_append(GTK_BOX(row), l);
	return row;
}

/* The list, the time box, the buttons and the clock, from P.edit. */
static void refresh(void)
{
	PingWindow win[MAX_WINDOWS];
	int opens[MAX_PINGS];
	GtkWidget* c;

	P.filling = TRUE;
	while ((c = gtk_widget_get_first_child(P.list)) != NULL) gtk_list_box_remove(GTK_LIST_BOX(P.list), c);
	pingWindows(&P.edit, 1, win, MAX_WINDOWS, opens);
	for (int k = 0; k < P.edit.n; k++) gtk_list_box_append(GTK_LIST_BOX(P.list), listRow(k, win, opens));
	if (P.sel >= P.edit.n) P.sel = P.edit.n - 1;
	if (P.sel >= 0) gtk_list_box_select_row(GTK_LIST_BOX(P.list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(P.list), P.sel));
	P.filling = FALSE;
	if (P.sel >= 0) setTime(P.time, P.edit.at[P.sel]);
	gtk_widget_set_sensitive(P.time, P.edit.enabled && P.sel >= 0);
	gtk_widget_set_sensitive(P.remove, P.edit.enabled && P.sel >= 0);
	gtk_widget_set_sensitive(P.add, P.edit.enabled && P.edit.n < MAX_PINGS);
	gtk_widget_set_sensitive(P.list, P.edit.enabled);
	gtk_widget_set_sensitive(P.suggest, P.edit.enabled);
	for (int d = 0; d < 7; d++) gtk_widget_set_sensitive(P.day[d], P.edit.enabled);
	gtk_widget_queue_draw(P.clock);
}

/* After a time changed: sorted again, and the ping that moved stays selected. */
static void retidy(int keepMinute)
{
	pingTidy(&P.edit);
	P.sel = -1;
	for (int i = 0; i < P.edit.n; i++) if (P.edit.at[i] == keepMinute) P.sel = i;
	refresh();
}

/* Moves the selected ping; refused when another ping is already at that minute. A ping put
 * exactly on the hour a window ends goes one minute later, after the reset. */
static void movePing(int minute)
{
	PingWindow w[MAX_WINDOWS];
	int n;

	if (P.sel < 0) return;
	minute = ((minute % DAY_MIN) + DAY_MIN) % DAY_MIN;
	n = pingWindows(&P.edit, 1, w, MAX_WINDOWS, NULL);
	for (int k = 0; k < n; k++)
		if (w[k].ping != P.sel && w[k].end % DAY_MIN == minute) minute++;
	for (int i = 0; i < P.edit.n; i++) if (i != P.sel && P.edit.at[i] == minute) return;
	P.edit.at[P.sel] = minute;
	retidy(minute);
}

static void addPing(int minute)
{
	if (P.edit.n >= MAX_PINGS) return;
	minute = ((minute % DAY_MIN) + DAY_MIN) % DAY_MIN;
	for (int i = 0; i < P.edit.n; i++) if (P.edit.at[i] == minute) return;
	P.edit.at[P.edit.n++] = minute;
	retidy(minute);
}

static void statusText(int taskCode)
{
	char when[32], detail[200], retry[16], *a, *b, *both;
	int what;

	a = taskCode ? TR(S_PING_TASK_FAIL, taskCode) : g_strdup(T(pingTaskExists() ? S_PING_TASK_ON : S_PING_TASK_OFF));
	if (!pingLastLine(when, sizeof when, &what, detail, sizeof detail, retry, sizeof retry)) b = g_strdup(T(S_PING_NONE));
	else if (what == PING_SENT) b = TR(S_PING_LAST_SENT, when);
	else if (what == PING_OPEN && *retry) b = TR(S_PING_LAST_RETRY, when, detail, retry);
	else if (what == PING_OPEN) b = TR(S_PING_LAST_OPEN, when, detail);
	else b = TR(S_PING_LAST_FAIL, when, detail);
	both = g_strdup_printf("%s  %s", a, b);
	gtk_label_set_text(GTK_LABEL(P.status), both);
	g_free(both);
	g_free(b);
	g_free(a);
}

/* ------------------------------------------------------------------ the clock */

typedef struct {
	double cx, cy, rOuter, rWork, rWin;
} Dial;

static Dial dialOf(int w, int h)
{
	Dial d;
	double size = MIN(w, h);

	d.cx = w / 2.0;
	d.cy = h / 2.0;
	d.rOuter = size / 2 - 2;
	d.rWork = d.rOuter - 40;
	d.rWin = d.rOuter - 70;
	return d;
}

static double angleOf(int minute) { return (minute * 360.0 / DAY_MIN - 90.0) * G_PI / 180.0; }

static void pointAt(const Dial* d, int minute, double r, double* x, double* y)
{
	*x = d->cx + r * cos(angleOf(minute));
	*y = d->cy + r * sin(angleOf(minute));
}

static void arc(cairo_t* cr, const Dial* d, double r, double width, guint32 c, double alpha, int from, int to, gboolean round)
{
	if (to <= from) return;
	rgb(cr, c, alpha);
	cairo_set_line_width(cr, width);
	cairo_set_line_cap(cr, round ? CAIRO_LINE_CAP_ROUND : CAIRO_LINE_CAP_BUTT);
	cairo_new_path(cr);
	cairo_arc(cr, d->cx, d->cy, r, angleOf(from), angleOf(to));
	cairo_stroke(cr);
}

/* An arc of [from, to) minutes that may pass midnight, cut where it does. */
static void dayArc(cairo_t* cr, const Dial* d, double r, double width, guint32 c, double alpha, int from, int to)
{
	for (int k = -1; k <= 1; k++)
		arc(cr, d, r, width, c, alpha, MAX(from + k * DAY_MIN, 0), MIN(to + k * DAY_MIN, DAY_MIN), FALSE);
}

static void dot(cairo_t* cr, double x, double y, double r, guint32 fill, guint32 ring, double ringWidth)
{
	cairo_new_path(cr);
	cairo_arc(cr, x, y, r, 0, 2 * G_PI);
	rgb(cr, fill, 1);
	if (ringWidth > 0)
	{
		cairo_fill_preserve(cr);
		rgb(cr, ring, 1);
		cairo_set_line_width(cr, ringWidth);
		cairo_stroke(cr);
	}
	else cairo_fill(cr);
}

/* Text centred on (x, y). */
static void text(cairo_t* cr, GtkWidget* w, const char* t, double x, double y, double size, gboolean bold, const GdkRGBA* c)
{
	PangoLayout* l = gtk_widget_create_pango_layout(w, t);
	PangoFontDescription* f = pango_font_description_copy(pango_context_get_font_description(pango_layout_get_context(l)));
	int tw, th;

	pango_font_description_set_absolute_size(f, size * PANGO_SCALE);
	pango_font_description_set_weight(f, bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
	pango_layout_set_font_description(l, f);
	pango_layout_set_alignment(l, PANGO_ALIGN_CENTER);
	pango_layout_get_pixel_size(l, &tw, &th);
	gdk_cairo_set_source_rgba(cr, c);
	cairo_move_to(cr, x - tw / 2.0, y - th / 2.0);
	pango_cairo_show_layout(cr, l);
	pango_font_description_free(f);
	g_object_unref(l);
}

static void drawClock(GtkDrawingArea* area, cairo_t* cr, int w, int h, gpointer data)
{
	PingWindow win[MAX_WINDOWS];
	int opens[MAX_PINGS], n, fresh, without;
	Dial d = dialOf(w, h);
	double band = 22;

	(void)data;
	/* the face, the hours and their numbers */
	dot(cr, d.cx, d.cy, d.rOuter, C_FACE, 0, 0);
	for (int hr = 0; hr < 24; hr++)
	{
		double x1, y1, x2, y2;
		pointAt(&d, hr * 60, d.rOuter - 4, &x1, &y1);
		pointAt(&d, hr * 60, d.rOuter - (hr % 3 ? 8 : 11), &x2, &y2);
		rgb(cr, C_TICK, 1);
		cairo_set_line_width(cr, hr % 3 ? 1 : 2);
		cairo_move_to(cr, x1, y1);
		cairo_line_to(cr, x2, y2);
		cairo_stroke(cr);
		if (hr % 3 == 0)
		{
			char t[4];
			g_snprintf(t, sizeof t, "%d", hr);
			pointAt(&d, hr * 60, d.rOuter - 22, &x1, &y1);
			text(cr, GTK_WIDGET(area), t, x1, y1, 12, hr % 6 == 0, &INK_DIM);
		}
	}

	/* the working hours: a green band with a handle at each end */
	arc(cr, &d, d.rWork, 8, C_WORK, 0.15, 0, DAY_MIN, FALSE);
	arc(cr, &d, d.rWork, 8, C_WORK, 1, P.edit.workFrom, P.edit.workTo, TRUE);

	/* the windows: faint all along, bright over the working hours, a gap at each reset */
	n = P.edit.enabled ? pingWindows(&P.edit, 1, win, MAX_WINDOWS, opens) : pingWindows(&P.edit, 0, win, MAX_WINDOWS, NULL);
	for (int k = 0; k < n; k++)
	{
		guint32 c = windowColour(win, k);
		int s = win[k].start + 2, e = win[k].end - 2;
		dayArc(cr, &d, d.rWin, band, c, 0.32, s, e);
		for (int day = -1; day <= 1; day++)
		{
			int lo = MAX(s, P.edit.workFrom + day * DAY_MIN), hi = MIN(e, P.edit.workTo + day * DAY_MIN);
			if (hi > lo) dayArc(cr, &d, d.rWin, band, c, 1, lo, hi);
		}
	}
	for (int k = 0; k < 2; k++)
	{
		double x, y;
		pointAt(&d, k ? P.edit.workTo : P.edit.workFrom, d.rWork, &x, &y);
		dot(cr, x, y, 7, 0xFFFFFF, C_WORK, 2);
	}

	/* the pings */
	if (P.edit.enabled)
		for (int k = 0; k < P.edit.n; k++)
		{
			double x, y;
			pointAt(&d, P.edit.at[k], d.rWin, &x, &y);
			dot(cr, x, y, k == P.sel ? 10 : 8, opens[k] >= 0 ? windowColour(win, opens[k]) : C_OWN, 0xFFFFFF, k == P.sel ? 3 : 2);
		}

	/* now */
	{
		GDateTime* now = g_date_time_new_now_local();
		int m = g_date_time_get_hour(now) * 60 + g_date_time_get_minute(now);
		double x1, y1, x2, y2;
		g_date_time_unref(now);
		pointAt(&d, m, d.rWin - band / 2 - 4, &x1, &y1);
		pointAt(&d, m, d.rOuter - 2, &x2, &y2);
		rgb(cr, C_NOW, 1);
		cairo_set_line_width(cr, 2);
		cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
		cairo_move_to(cr, x1, y1);
		cairo_line_to(cr, x2, y2);
		cairo_stroke(cr);
	}

	/* the middle: how many fresh limits the working day sees */
	fresh = pingFreshLimits(&P.edit, P.edit.enabled);
	without = pingFreshLimits(&P.edit, 0);
	{
		char t[16], *w2;
		GdkRGBA green = { 0x22 / 255.0f, 0xA5 / 255.0f, 0x5B / 255.0f, 1 };
		g_snprintf(t, sizeof t, "%d", fresh);
		text(cr, GTK_WIDGET(area), t, d.cx, d.cy - 40, 44, TRUE, fresh > without ? &green : &INK);
		text(cr, GTK_WIDGET(area), T(S_PING_FRESH), d.cx, d.cy + 6, 12, FALSE, &INK);
		w2 = TR(S_PING_WITHOUT, without);
		text(cr, GTK_WIDGET(area), w2, d.cx, d.cy + 34, 11, FALSE, &INK_DIM);
		g_free(w2);
		{
			/* the time of this computer, which the pings and the hand of the clock follow */
			GDateTime* now = g_date_time_new_now_local();
			char* hm = g_date_time_format(now, "%H:%M");
			GdkRGBA red = { 0xE5 / 255.0f, 0x48 / 255.0f, 0x4D / 255.0f, 1 };
			w2 = TR(S_PING_NOW, hm);
			text(cr, GTK_WIDGET(area), w2, d.cx, d.cy + 54, 11, TRUE, &red);
			g_free(w2);
			g_free(hm);
			g_date_time_unref(now);
		}
	}
}

/* The minute of the day under a point, and its distance from the centre. */
static int minuteAt(const Dial* d, double x, double y, double* dist)
{
	double a = atan2(y - d->cy, x - d->cx) * 180.0 / G_PI + 90.0;

	if (a < 0) a += 360.0;
	*dist = hypot(x - d->cx, y - d->cy);
	return (int)(a * DAY_MIN / 360.0 + 0.5) % DAY_MIN;
}

static gboolean closeTo(const Dial* d, int minute, double r, double x, double y, double reach)
{
	double px, py;

	pointAt(d, minute, r, &px, &py);
	return hypot(px - x, py - y) <= reach;
}

static int snap(int m, int step) { return ((m + step / 2) / step * step) % DAY_MIN; }

static Dial clockDial(void) { return dialOf(gtk_widget_get_width(P.clock), gtk_widget_get_height(P.clock)); }

static void onDragBegin(GtkGestureDrag* g, double x, double y, gpointer data)
{
	Dial d = clockDial();

	(void)g; (void)data;
	P.drag = 0;
	P.dragX = x;
	P.dragY = y;
	if (closeTo(&d, P.edit.workFrom, d.rWork, x, y, 12)) P.drag = 2;
	else if (closeTo(&d, P.edit.workTo % DAY_MIN, d.rWork, x, y, 12)) P.drag = 3;
	else if (P.edit.enabled)
		for (int k = 0; k < P.edit.n; k++)
			if (closeTo(&d, P.edit.at[k], d.rWin, x, y, 13)) { P.sel = k; P.drag = 1; refresh(); break; }
}

static void onDragUpdate(GtkGestureDrag* g, double dx, double dy, gpointer data)
{
	Dial d = clockDial();
	double dist;
	int m = minuteAt(&d, P.dragX + dx, P.dragY + dy, &dist);

	(void)g; (void)data;
	if (P.drag == 1) { if (P.sel >= 0 && snap(m, 5) != P.edit.at[P.sel]) movePing(snap(m, 5)); return; }
	m = snap(m, 15);
	if (P.drag == 2 && m < P.edit.workTo - 15) { P.edit.workFrom = m; setTime(P.from, m); }
	else if (P.drag == 3)
	{
		if (m == 0) m = DAY_MIN;
		if (m > P.edit.workFrom + 15) { P.edit.workTo = m; setTime(P.to, m); }
	}
	else return;
	refresh();
}

static void onClockPress(GtkGestureClick* g, int nPress, double x, double y, gpointer data)
{
	Dial d = clockDial();
	double dist;
	int m = minuteAt(&d, x, y, &dist);

	(void)g; (void)data;
	if (nPress == 2 && P.edit.enabled && dist > d.rWin - 24 && dist < d.rWork + 12) addPing(snap(m, 5));
}

/* ------------------------------------------------------------------ the controls */

static void onOn(GtkCheckButton* b, gpointer data)
{
	(void)data;
	P.edit.enabled = gtk_check_button_get_active(b);
	if (P.edit.enabled && !P.edit.n) { pingSuggest(&P.edit); P.sel = 0; }
	refresh();
}

static void onDay(GtkCheckButton* b, gpointer data)
{
	int bit = 1 << GPOINTER_TO_INT(data);
	P.edit.days = gtk_check_button_get_active(b) ? P.edit.days | bit : P.edit.days & ~bit;
}

static void onHours(GtkSpinButton* s, gpointer data)
{
	int m = (int)gtk_spin_button_get_value(s);

	(void)data;
	if (P.filling) return;
	if (GTK_WIDGET(s) == P.from) P.edit.workFrom = MIN(m, DAY_MIN - 15);
	else P.edit.workTo = m ? m : DAY_MIN;
	if (P.edit.workTo <= P.edit.workFrom)
	{
		P.edit.workTo = MIN(P.edit.workFrom + 15, DAY_MIN);
		setTime(P.to, P.edit.workTo);
	}
	refresh();
}

static void onTime(GtkSpinButton* s, gpointer data)
{
	(void)data;
	if (!P.filling && P.sel >= 0 && (int)gtk_spin_button_get_value(s) != P.edit.at[P.sel]) movePing((int)gtk_spin_button_get_value(s));
}

static void onRow(GtkListBox* l, GtkListBoxRow* r, gpointer data)
{
	(void)l; (void)data;
	if (P.filling || !r) return;
	P.sel = gtk_list_box_row_get_index(r);
	refresh();
}

static void onAdd(GtkButton* b, gpointer data) { (void)b; (void)data; addPing(P.sel >= 0 ? P.edit.at[P.sel] + 60 : P.edit.workFrom); }

static void onRemove(GtkButton* b, gpointer data)
{
	(void)b; (void)data;
	if (P.sel < 0) return;
	memmove(&P.edit.at[P.sel], &P.edit.at[P.sel + 1], sizeof(int) * (size_t)(P.edit.n - P.sel - 1));
	P.edit.n--;
	refresh();
}

static void onSuggest(GtkButton* b, gpointer data) { (void)b; (void)data; pingSuggest(&P.edit); P.sel = 0; refresh(); }

/* The crontab first: the plan is kept, and shown on the widget, only once it was accepted. */
static void onOk(GtkButton* b, gpointer data)
{
	PingPlan before = gPing;
	int code;

	(void)b; (void)data;
	if (P.edit.enabled && !P.edit.days) { showMessage(P.win, T(S_PING_NEED_DAY)); return; }
	if (P.edit.enabled && !P.edit.n) { showMessage(P.win, T(S_PING_NEED_TIME)); return; }
	gPing = P.edit;
	if ((code = pingApply()) != 0) { gPing = before; statusText(code); return; }   /* stays open, saying why */
	if (memcmp(&before, &gPing, sizeof gPing)) pingDropRetry();   /* it was worked out from the old plan */
	configSave();
	relayout();                         /* the badge on the widget */
	gtk_window_destroy(P.win);
}

static void onCancel(GtkButton* b, gpointer data) { (void)b; (void)data; gtk_window_destroy(P.win); }

static gboolean onMinute(gpointer data)
{
	(void)data;
	gtk_widget_queue_draw(P.clock);     /* the hand of the clock */
	return G_SOURCE_CONTINUE;
}

static void onDestroy(GtkWidget* w, gpointer data)
{
	(void)w; (void)data;
	if (P.minute) g_source_remove(P.minute);
	P.minute = 0;
	P.win = NULL;
}

void pingWindow(GtkWindow* owner)
{
	GtkWidget *root, *row, *side, *days, *hours, *scroll, *line, *buttons, *ok, *cancel;
	GtkGesture* g;

	if (P.win) { gtk_window_present(P.win); return; }
	P.edit = gPing;
	P.sel = P.edit.n ? 0 : -1;
	P.drag = 0;
	P.win = GTK_WINDOW(gtk_window_new());
	gtk_window_set_title(P.win, T(S_PING_TITLE));
	gtk_window_set_transient_for(P.win, owner);
	gtk_window_set_modal(P.win, TRUE);
	gtk_window_set_default_size(P.win, 780, -1);
	g_signal_connect(P.win, "destroy", G_CALLBACK(onDestroy), NULL);
	root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	setMargins(root, 20, 16, 16);

	P.on = gtk_check_button_new_with_label(T(S_PING_ON));
	gtk_check_button_set_active(GTK_CHECK_BUTTON(P.on), P.edit.enabled);
	gtk_box_append(GTK_BOX(root), P.on);

	row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
	P.clock = gtk_drawing_area_new();
	gtk_widget_set_size_request(P.clock, 330, 330);
	gtk_widget_set_hexpand(P.clock, TRUE);
	gtk_widget_set_vexpand(P.clock, TRUE);
	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(P.clock), drawClock, NULL, NULL);
	g = gtk_gesture_drag_new();
	g_signal_connect(g, "drag-begin", G_CALLBACK(onDragBegin), NULL);
	g_signal_connect(g, "drag-update", G_CALLBACK(onDragUpdate), NULL);
	gtk_widget_add_controller(P.clock, GTK_EVENT_CONTROLLER(g));
	g = gtk_gesture_click_new();
	g_signal_connect(g, "pressed", G_CALLBACK(onClockPress), NULL);
	gtk_widget_add_controller(P.clock, GTK_EVENT_CONTROLLER(g));
	gtk_box_append(GTK_BOX(row), P.clock);

	side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_hexpand(side, TRUE);
	gtk_box_append(GTK_BOX(side), heading(T(S_PING_DAYS)));
	days = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	for (int d = 0; d < 7; d++)
	{
		P.day[d] = gtk_check_button_new_with_label(T(S_DAY_MON + d));
		gtk_check_button_set_active(GTK_CHECK_BUTTON(P.day[d]), (P.edit.days >> d) & 1);
		g_signal_connect(P.day[d], "toggled", G_CALLBACK(onDay), GINT_TO_POINTER(d));
		gtk_box_append(GTK_BOX(days), P.day[d]);
	}
	gtk_box_append(GTK_BOX(side), days);
	gtk_box_append(GTK_BOX(side), heading(T(S_PING_HOURS)));
	hours = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	P.from = timeBox(0, DAY_MIN - 15, 15);
	P.to = timeBox(15, DAY_MIN, 15);
	gtk_box_append(GTK_BOX(hours), P.from);
	gtk_box_append(GTK_BOX(hours), gtk_label_new(T(S_PING_TO)));
	gtk_box_append(GTK_BOX(hours), P.to);
	gtk_box_append(GTK_BOX(side), hours);
	gtk_box_append(GTK_BOX(side), heading(T(S_PING_TIMES)));
	P.list = gtk_list_box_new();
	gtk_widget_add_css_class(P.list, "boxed-list");
	g_signal_connect(P.list, "row-selected", G_CALLBACK(onRow), NULL);
	scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), P.list);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 150);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(side), scroll);
	line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	P.time = timeBox(0, DAY_MIN - 1, 1);
	P.add = gtk_button_new_with_label(T(S_PING_ADD));
	P.remove = gtk_button_new_with_label(T(S_BTN_REMOVE));
	P.suggest = gtk_button_new_with_label(T(S_PING_SUGGEST));
	gtk_box_append(GTK_BOX(line), P.time);
	gtk_box_append(GTK_BOX(line), P.add);
	gtk_box_append(GTK_BOX(line), P.remove);
	gtk_box_append(GTK_BOX(line), P.suggest);
	gtk_box_append(GTK_BOX(side), line);
	gtk_box_append(GTK_BOX(row), side);
	gtk_box_append(GTK_BOX(root), row);

	gtk_box_append(GTK_BOX(root), label(T(S_PING_HELP), FALSE, TRUE));
	P.status = label("", FALSE, FALSE);
	gtk_box_append(GTK_BOX(root), P.status);

	buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(buttons, GTK_ALIGN_END);
	cancel = gtk_button_new_with_label(T(S_BTN_CANCEL));
	ok = gtk_button_new_with_label(T(S_BTN_OK));
	gtk_widget_add_css_class(ok, "suggested-action");
	gtk_box_append(GTK_BOX(buttons), cancel);
	gtk_box_append(GTK_BOX(buttons), ok);
	gtk_box_append(GTK_BOX(root), buttons);

	setTime(P.from, P.edit.workFrom);
	setTime(P.to, P.edit.workTo);
	g_signal_connect(P.on, "toggled", G_CALLBACK(onOn), NULL);
	g_signal_connect(P.from, "value-changed", G_CALLBACK(onHours), NULL);
	g_signal_connect(P.to, "value-changed", G_CALLBACK(onHours), NULL);
	g_signal_connect(P.time, "value-changed", G_CALLBACK(onTime), NULL);
	g_signal_connect(P.add, "clicked", G_CALLBACK(onAdd), NULL);
	g_signal_connect(P.remove, "clicked", G_CALLBACK(onRemove), NULL);
	g_signal_connect(P.suggest, "clicked", G_CALLBACK(onSuggest), NULL);
	g_signal_connect(ok, "clicked", G_CALLBACK(onOk), NULL);
	g_signal_connect(cancel, "clicked", G_CALLBACK(onCancel), NULL);
	gtk_window_set_default_widget(P.win, ok);
	statusText(0);
	refresh();
	gtk_window_set_child(P.win, root);
	layoutLimit(P.win);
	P.minute = g_timeout_add_seconds(60, onMinute, NULL);
	gtk_window_present(P.win);
}
