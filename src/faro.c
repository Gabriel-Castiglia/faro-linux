/**
  faro.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  The program: the widget window, its menu, measuring every computer on a timer, and the
  command line. The widget can be dragged anywhere; its header has Measure now, Settings,
  Minimize and Close (Faro ends). A right click opens the menu.
**/

#include "faro.h"

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>

#define UI_STRINGS_TABLE
#include "ui_strings.h"

#define LOGIN_WARN_SECONDS (3 * 24 * 3600)

Source gSrc[MAX_SOURCES];
Usage gUse[MAX_SOURCES];
int gSrcCount;
GtkWindow* gWidget;
gboolean gDemo;

static GtkApplication* gApp;
static gboolean gOpenSettings;           /* --settings */
static GtkWidget* gArea;

#define MAX_COPIES 8
static GtkWindow* gCopy[MAX_COPIES];     /* the widget again, one on each other screen (X11) */
static int gCopies;
static guint gTimer;

const char* T(int id)
{
	if (id < 0 || id >= S_COUNT) return "";
	return UI_STRINGS[gCfg.lang][id] ? UI_STRINGS[gCfg.lang][id] : UI_STRINGS[LANG_EN][id];
}

char* TR(int id, ...)
{
	va_list ap;
	char* s;

	va_start(ap, id);
	s = g_strdup_vprintf(T(id), ap);
	va_end(ap);
	return s;
}

gint64 now(void) { return g_get_real_time() / G_USEC_PER_SEC; }

/* ------------------------------------------------------------------ texts of the widget */

/* A Unix time as local date and time in the interface's language: "Tue 15 09:00", or only
 * "09:00" when the day does not matter. */
static void localWhen(gint64 t, gboolean withDay, char* out, int cap)
{
	GDateTime* d = g_date_time_new_from_unix_local(t);
	char** days;
	const char* day;

	if (!d) { out[0] = 0; return; }
	days = g_strsplit(T(S_WEEKDAYS), " ", 7);
	day = g_strv_length(days) == 7 ? days[g_date_time_get_day_of_week(d) - 1] : "";
	if (!withDay) g_snprintf(out, cap, "%02d:%02d", g_date_time_get_hour(d), g_date_time_get_minute(d));
	else if (gCfg.lang == LANG_JP)
		g_snprintf(out, cap, "%d/%d(%s) %02d:%02d", g_date_time_get_month(d), g_date_time_get_day_of_month(d), day,
		           g_date_time_get_hour(d), g_date_time_get_minute(d));
	else
		g_snprintf(out, cap, "%s %d %02d:%02d", day, g_date_time_get_day_of_month(d), g_date_time_get_hour(d),
		           g_date_time_get_minute(d));
	g_strfreev(days);
	g_date_time_unref(d);
}

void formatReset(gint64 t, gboolean weekly, char* out, int cap)
{
	char when[64];

	out[0] = 0;
	if (!t) return;
	if (t <= now()) { g_strlcpy(out, T(S_RESET_PASSED), cap); return; }
	localWhen(t, weekly || t - now() > 20 * 3600, when, sizeof when);
	g_snprintf(out, cap, T(S_RESETS_AT), when);
}

static void ago(gint64 t, char* out, int cap)
{
	gint64 d = now() - t;

	if (d < 60) g_strlcpy(out, T(S_AGO_NOW), cap);
	else if (d < 3600) g_snprintf(out, cap, T(S_AGO_MIN), (int)(d / 60));
	else if (d < 48 * 3600) g_snprintf(out, cap, T(S_AGO_HOURS), (int)(d / 3600));
	else g_snprintf(out, cap, T(S_AGO_DAYS), (int)(d / 86400));
}

void describeError(int e, const char* errText, char* out, int cap)
{
	static const int text[] = { S_ERR_OTHER, S_ERR_NOLOGIN, S_ERR_NOCLAUDE, S_ERR_EXPIRED, S_ERR_NET, S_ERR_REPLY,
	                            S_ERR_SSH, S_ERR_NOSSH, S_ERR_TIMEOUT, S_ERR_START, S_ERR_OTHER };

	e = CLAMP(e, 0, ERR_OTHER);
	/* the probe's own words help where the short text cannot say enough */
	if ((e == ERR_SSH || e == ERR_OTHER || e == ERR_NET) && errText && errText[0])
		g_snprintf(out, cap, "%s (%s)", T(text[e]), errText);
	else g_strlcpy(out, T(text[e]), cap);
}

int sourceStatus(int i, char* out, int cap)
{
	const Usage* u = &gUse[i];
	char a[48], why[240], when[64];

	if (u->off)
	{
		ago(u->goodAt, a, sizeof a);
		if (u->have) g_snprintf(out, cap, T(u->noSsh ? S_ST_NO_SSH : S_ST_OFF), a);
		else g_strlcpy(out, T(u->noSsh ? S_ST_NO_SSH_ONLY : S_ST_OFF_ONLY), cap);
		return 0;
	}
	if (!u->have)
	{
		if (u->busy) { g_strlcpy(out, T(S_ST_MEASURING), cap); return 0; }
		if (u->errCode)
		{
			describeError(u->errCode, u->errText, why, sizeof why);
			g_snprintf(out, cap, T(S_ST_FAILED), why);
			return 2;
		}
		g_strlcpy(out, T(S_ST_WAITING), cap);
		return 0;
	}
	ago(u->goodAt, a, sizeof a);
	if (u->last.loginEnds && u->last.loginEnds - now() < LOGIN_WARN_SECONDS)
	{
		localWhen(u->last.loginEnds, TRUE, when, sizeof when);
		g_snprintf(out, cap, T(u->last.loginEnds <= now() ? S_ST_LOGIN_ENDED : S_ST_LOGIN_ENDS), when);
		return u->last.loginEnds <= now() ? 2 : 1;
	}
	if (u->errCode && u->failedAt >= u->goodAt)
	{
		describeError(u->errCode, u->errText, why, sizeof why);
		g_snprintf(out, cap, T(S_ST_STALE), a, why);
		return 1;
	}
	g_snprintf(out, cap, T(u->busy ? S_ST_FRESH_BUSY : S_ST_FRESH), a);
	return 0;
}

/* ------------------------------------------------------------------ measuring */

static void onResult(ProbeResult* r, gpointer data);

static void measure(int i)
{
	if (gUse[i].busy) return;
	gUse[i].busy = 1;
	probeStart(&gSrc[i], gUse[i].fails, onResult, NULL);
}

/* The tries that tell whether a computer is off come one minute apart, not one interval. */
static gboolean onRetry(gpointer id)
{
	for (int i = 0; i < gSrcCount; i++)
		if (gSrc[i].id == GPOINTER_TO_INT(id) && gUse[i].fails) { measure(i); relayout(); }
	return G_SOURCE_REMOVE;
}

static void onResult(ProbeResult* r, gpointer data)
{
	int i;

	(void)data;
	for (i = 0; i < gSrcCount && gSrc[i].id != r->id; i++) {}
	if (i < gSrcCount)
	{
		if (r->osFound) gSrc[i].osFound = r->osFound;
		usageTake(&gUse[i], r, now());
		lastSave();
		if (!r->ok && gUse[i].fails < FAILS_BEFORE_PING && mayBeOff(r))
			g_timeout_add_seconds(60, onRetry, GINT_TO_POINTER(r->id));
		relayout();
		settingsRefresh();
	}
	g_free(r);
}

void measureAll(void)
{
	if (gDemo) return;
	for (int i = 0; i < gSrcCount; i++) measure(i);
	relayout();
}

static gboolean onTimer(gpointer data)
{
	(void)data;
	measureAll();
	return G_SOURCE_CONTINUE;
}

void restartTimer(void)
{
	if (gTimer) g_source_remove(gTimer);
	gTimer = g_timeout_add_seconds((guint)gCfg.interval * 60, onTimer, NULL);
}

static gboolean onMinute(gpointer data)
{
	(void)data;
	relayout();                         /* "measured N min ago" moves on */
	return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ the window */

static gboolean screenAt(int x, int y, GdkRectangle* out);

char* screenKey(const GdkRectangle* g)
{
	return g_strdup_printf("%d_%d_%d_%d", g->x, g->y, g->width, g->height);
}

int screenSize(const GdkRectangle* g)
{
	char* key = screenKey(g);
	gpointer v;
	gboolean kept = g_hash_table_lookup_extended(gCfg.sizes, key, NULL, &v);

	g_free(key);
	return kept ? CLAMP(GPOINTER_TO_INT(v), SCREEN_SIZE_MIN, SCREEN_SIZE_MAX) : 100;
}

/* The screen a widget window stands on: where the window system shows it, or, before it is
 * shown, the place it is going to (a copy's, or the widget's own as kept in faro.ini). */
static gboolean screenOf(GtkWindow* w, GdkRectangle* out)
{
	GdkSurface* s = gtk_native_get_surface(GTK_NATIVE(w));
	GdkMonitor* m = s ? gdk_display_get_monitor_at_surface(gdk_display_get_default(), s) : NULL;
	int* at = g_object_get_data(G_OBJECT(w), "faro-at");
	int x, y;

	if (m && gtk_widget_get_mapped(GTK_WIDGET(w))) { gdk_monitor_get_geometry(m, out); return TRUE; }
	if (at) return screenAt(at[0], at[1], out);
	if (x11Position(w, &x, &y)) return screenAt(x, y, out);
	return gCfg.x != INT_MIN && screenAt(gCfg.x, gCfg.y, out);
}

/* How much a widget window is drawn larger or smaller than normal: the size kept for its screen.
 * The drawing (draw.c) is always laid out at size 1; the area scales it, and the pointer back. */
static double zoomOf(GtkWidget* area)
{
	gpointer z = g_object_get_data(G_OBJECT(area), "faro-zoom");
	return z ? GPOINTER_TO_INT(z) / 100.0 : 1.0;
}

static void redraw(GtkWidget* area)
{
	GtkWindow* w = GTK_WINDOW(gtk_widget_get_root(area));
	GdkRectangle g;
	double k;

	g_object_set_data(G_OBJECT(area), "faro-zoom", GINT_TO_POINTER(w && screenOf(w, &g) ? screenSize(&g) : 100));
	k = zoomOf(area);
	gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), (int)ceil(widgetWidth() * k));
	gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), (int)ceil(widgetHeight() * k));
	gtk_widget_queue_draw(area);
}

void relayout(void)
{
	if (!gArea) return;
	redraw(gArea);
	for (int i = 0; i < gCopies; i++) redraw(gtk_window_get_child(gCopy[i]));
}

/* The widget moved back inside its screen, if it reaches past an edge (after growing). */
static void keepInside(void)
{
	GdkRectangle g;
	int x, y, w, h;
	double k;

	if (!gWidget || !x11Position(gWidget, &x, &y) || !screenAt(x, y, &g)) return;
	k = zoomOf(gArea);
	w = (int)ceil(widgetWidth() * k);
	h = (int)ceil(widgetHeight() * k);
	gCfg.x = CLAMP(x, g.x, g.x + MAX(g.width - w, 0));
	gCfg.y = CLAMP(y, g.y, g.y + MAX(g.height - h, 0));
	if (gCfg.x != x || gCfg.y != y) { x11Place(gWidget, gCfg.x, gCfg.y); configSave(); }
}

void setScreenSize(const GdkRectangle* g, int percent)
{
	g_hash_table_insert(gCfg.sizes, screenKey(g), GINT_TO_POINTER(CLAMP(percent, SCREEN_SIZE_MIN, SCREEN_SIZE_MAX)));
	configSave();
	relayout();
	keepInside();                       /* grown, the widget may reach past the screen's edge */
	syncScreens();                      /* the copies stand anew, kept inside their screens */
}

int widgetScreen(void)
{
	GListModel* list = gdk_display_get_monitors(gdk_display_get_default());
	GdkRectangle here;
	int found = -1;

	if (!gWidget || !screenOf(gWidget, &here)) return -1;
	for (guint i = 0; i < g_list_model_get_n_items(list) && found < 0; i++)
	{
		GdkMonitor* m = g_list_model_get_item(list, i);
		GdkRectangle g;
		gdk_monitor_get_geometry(m, &g);
		if (gdk_rectangle_equal(&g, &here)) found = (int)i;
		g_object_unref(m);
	}
	return found;
}

static void redrawAll(void)
{
	if (gArea) gtk_widget_queue_draw(gArea);
	for (int i = 0; i < gCopies; i++) gtk_widget_queue_draw(gtk_window_get_child(gCopy[i]));
}

static void savePosition(void)
{
	int x, y;

	if (gWidget && x11Position(gWidget, &x, &y)) { gCfg.x = x; gCfg.y = y; configSave(); }
}

void quitFaro(void)
{
	savePosition();
	g_application_quit(G_APPLICATION(gApp));
}

static void draw(GtkDrawingArea* a, cairo_t* cr, int w, int h, gpointer data)
{
	double k = zoomOf(GTK_WIDGET(a));
	(void)w; (void)h; (void)data;
	cairo_scale(cr, k, k);
	drawWidget(cr);
}

/* A point on a widget window, as on the drawing at size 1. */
static int hitAt(GtkEventController* c, double x, double y)
{
	double k = zoomOf(gtk_event_controller_get_widget(c));
	return hitTest(x / k, y / k);
}

static void minimize(void)
{
	x11SkipTaskbar(gWidget, FALSE);     /* so that it can be found again in the taskbar */
	gtk_window_minimize(gWidget);
	for (int i = 0; i < gCopies; i++) gtk_window_minimize(gCopy[i]);
}

static void onButton(int hit)
{
	switch (hit)
	{
	case HIT_REFRESH:  measureAll(); break;
	case HIT_SETTINGS: openSettings(); break;
	case HIT_HIDE:     minimize(); break;
	case HIT_CLOSE:    quitFaro(); break;
	case HIT_PINGS:    openPings(); break;
	}
}

static void onMotion(GtkEventControllerMotion* c, double x, double y, gpointer data)
{
	int h = hitAt(GTK_EVENT_CONTROLLER(c), x, y);
	(void)data;
	if (h != gHover) { gHover = h; redrawAll(); }
}

static gboolean onTooltip(GtkWidget* w, int x, int y, gboolean keyboard, GtkTooltip* tip, gpointer data)
{
	static const int texts[HIT_COUNT] = { 0, S_TIP_REFRESH, S_TIP_SETTINGS, S_TIP_HIDE, S_TIP_CLOSE, S_PING_TITLE };
	double k = zoomOf(w);
	int h = keyboard ? HIT_NONE : hitTest(x / k, y / k);

	(void)data;
	if (!h) return FALSE;
	gtk_tooltip_set_text(tip, T(texts[h]));
	return TRUE;
}

static void onLeave(GtkEventControllerMotion* c, gpointer data)
{
	(void)c; (void)data;
	if (gHover) { gHover = HIT_NONE; redrawAll(); }
}

static gboolean gMoving;                 /* a press has started to move a widget window */

/* A press on a button is a click; anywhere else it moves the widget. */
static void onPress(GtkGestureClick* g, int n, double x, double y, gpointer data)
{
	GtkWidget* area = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
	GtkWidget* win = GTK_WIDGET(gtk_widget_get_root(area));
	GdkSurface* s = gtk_native_get_surface(GTK_NATIVE(win));
	GdkEvent* e = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(g));
	int hit = hitAt(GTK_EVENT_CONTROLLER(g), x, y);

	(void)n; (void)data;
	if (hit) { onButton(hit); return; }
	if (GDK_IS_TOPLEVEL(s) && e)
	{
		graphene_point_t in = GRAPHENE_POINT_INIT((float)x, (float)y), out = in;
		if (!gtk_widget_compute_point(area, win, &in, &out)) out = in;
		gdk_toplevel_begin_move(GDK_TOPLEVEL(s), gdk_event_get_device(e), GDK_BUTTON_PRIMARY, out.x, out.y,
		                        gdk_event_get_time(e));
		gMoving = TRUE;
	}
}

/* The screen (its area in the desktop) that holds a point. */
static gboolean screenAt(int x, int y, GdkRectangle* out)
{
	GListModel* list = gdk_display_get_monitors(gdk_display_get_default());
	gboolean found = FALSE;

	for (guint i = 0; i < g_list_model_get_n_items(list) && !found; i++)
	{
		GdkMonitor* m = g_list_model_get_item(list, i);
		gdk_monitor_get_geometry(m, out);
		found = x >= out->x && x < out->x + out->width && y >= out->y && y < out->y + out->height;
		g_object_unref(m);
	}
	return found;
}

/* The move is over when the pointer is released; the window manager may still be placing the
 * window, so the position is read a moment later. A copy keeps its place for its own screen. */
static gboolean savePositionLater(gpointer data)
{
	GtkWindow* moved = data;
	const char* key = g_object_get_data(G_OBJECT(moved), "faro-screen");
	int x, y;

	if (!key)
	{
		/* pressed and released where it was: there is nothing to keep, and no copy to make again */
		if (!x11Position(moved, &x, &y) || x != gCfg.x || y != gCfg.y)
		{
			savePosition();
			relayout();                 /* another screen may have another size... */
			syncScreens();              /* ...and a copy goes on the screen it left */
		}
	}
	else if (x11Position(moved, &x, &y))
	{
		g_hash_table_insert(gCfg.screens, g_strdup(key), g_strdup_printf("%d %d", x, y));
		configSave();
	}
	g_object_unref(moved);
	return G_SOURCE_REMOVE;
}

static void onRelease(GtkGestureClick* g, int n, double x, double y, gpointer data)
{
	GtkWidget* area = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));

	(void)n; (void)x; (void)y; (void)data;
	if (!gMoving) return;               /* a click on a button */
	gMoving = FALSE;
	g_timeout_add(400, savePositionLater, g_object_ref(gtk_widget_get_root(area)));
}

static GMenu* buildMenu(void)
{
	GMenu *m = g_menu_new(), *s1 = g_menu_new(), *s2 = g_menu_new(), *s3 = g_menu_new(), *theme = g_menu_new(),
	      *lang = g_menu_new(), *icon = g_menu_new();

	g_menu_append(s1, T(S_MENU_REFRESH), "app.refresh");
	g_menu_append(s1, T(S_MENU_SETTINGS), "app.settings");
	g_menu_append(s1, T(S_MENU_RESETPOS), "app.resetpos");
	for (int k = 0; k < THEME_COUNT; k++)
	{
		char* a = g_strdup_printf("app.theme(%d)", k);
		g_menu_append(theme, T(S_THEME_NIGHT + k), a);
		g_free(a);
	}
	for (int k = 0; k < ICON_COUNT; k++)
	{
		char* a = g_strdup_printf("app.icon(%d)", k);
		g_menu_append(icon, T(S_ICON_NIGHT + k), a);
		g_free(a);
	}
	for (int k = 0; k < LANG_COUNT; k++)
	{
		char* a = g_strdup_printf("app.lang(%d)", k);
		g_menu_append(lang, T(S_LANG_NAME_EN + k), a);
		g_free(a);
	}
	g_menu_append_submenu(s1, T(S_MENU_THEME), G_MENU_MODEL(theme));
	g_menu_append_submenu(s1, T(S_SET_ICON), G_MENU_MODEL(icon));
	g_menu_append_submenu(s1, T(S_MENU_LANG), G_MENU_MODEL(lang));
	g_menu_append(s2, T(S_MENU_UPDATES), "app.updates");
	g_menu_append(s2, T(S_MENU_ABOUT), "app.about");
	g_menu_append(s3, T(S_MENU_EXIT), "app.quit");
	g_menu_append_section(m, NULL, G_MENU_MODEL(s1));
	g_menu_append_section(m, NULL, G_MENU_MODEL(s2));
	g_menu_append_section(m, NULL, G_MENU_MODEL(s3));
	g_object_unref(s1); g_object_unref(s2); g_object_unref(s3);
	g_object_unref(theme); g_object_unref(lang); g_object_unref(icon);
	return m;
}

static void onRightClick(GtkGestureClick* g, int n, double x, double y, gpointer data)
{
	GMenu* m = buildMenu();
	GtkWidget* pop = gtk_popover_menu_new_from_model(G_MENU_MODEL(m));
	GdkRectangle at = { (int)x, (int)y, 1, 1 };

	(void)n; (void)data;
	gtk_widget_set_parent(pop, gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g)));
	gtk_popover_set_pointing_to(GTK_POPOVER(pop), &at);
	gtk_popover_set_has_arrow(GTK_POPOVER(pop), FALSE);
	g_signal_connect(pop, "closed", G_CALLBACK(gtk_widget_unparent), NULL);
	gtk_popover_popup(GTK_POPOVER(pop));
	g_object_unref(m);
}

/* The icon on the chosen tile colour, as the icon theme names it; g_free the result. */
static char* iconName(void) { return g_strdup_printf(APP_ID ".%s", ICON_KEYS[gCfg.icon]); }

static void applyIcon(void)
{
	char* name = iconName();
	gtk_window_set_default_icon_name(name);
	if (gWidget) gtk_window_set_icon_name(gWidget, name);
	g_free(name);
}

void setTheme(int theme)
{
	gCfg.theme = CLAMP(theme, 0, THEME_COUNT - 1);
	configSave();
	relayout();
	settingsRefresh();
}

void setOpacity(int percent)
{
	gCfg.opacity = clampOpacity(percent);
	configSave();
	relayout();
}

void setPalette(int palette)
{
	gCfg.palette = CLAMP(palette, 0, PALETTE_COUNT - 1);
	configSave();
	relayout();
}

void setIconColour(int colour)
{
	gCfg.icon = CLAMP(colour, 0, ICON_COUNT - 1);
	configSave();
	applyIcon();
	settingsRefresh();
}

void setLanguage(int lang)
{
	if (lang == gCfg.lang) return;
	gCfg.lang = CLAMP(lang, 0, LANG_COUNT - 1);
	configSave();
	relayout();
	settingsRefresh();
}

/* The widget sits on the desktop: no taskbar entry until it is minimized, and back to that
 * when it is shown again. The copies, which have no entry of their own, come back with it. */
static void onState(GdkToplevel* t, GParamSpec* p, gpointer data)
{
	static gboolean was;
	gboolean minimized = (gdk_toplevel_get_state(t) & GDK_TOPLEVEL_STATE_MINIMIZED) != 0;

	(void)p; (void)data;
	if (!minimized) x11SkipTaskbar(gWidget, TRUE);
	if (was && !minimized)
		for (int i = 0; i < gCopies; i++) gtk_window_unminimize(gCopy[i]);
	was = minimized;
}

static void onMap(GtkWidget* w, gpointer data)
{
	GdkSurface* s = gtk_native_get_surface(GTK_NATIVE(w));
	int* at = g_object_get_data(G_OBJECT(w), "faro-at");

	(void)data;
	redraw(gtk_window_get_child(GTK_WINDOW(w)));   /* at the size of the screen it goes on */
	if (at) x11Place(GTK_WINDOW(w), at[0], at[1]);
	else if (gCfg.x != INT_MIN)
	{
		/* inside its screen at that size, even when the size was made larger since */
		GdkRectangle g;
		double k = zoomOf(gtk_window_get_child(GTK_WINDOW(w)));
		if (screenAt(gCfg.x, gCfg.y, &g))
		{
			gCfg.x = CLAMP(gCfg.x, g.x, g.x + MAX(g.width - (int)ceil(widgetWidth() * k), 0));
			gCfg.y = CLAMP(gCfg.y, g.y, g.y + MAX(g.height - (int)ceil(widgetHeight() * k), 0));
		}
		x11Place(GTK_WINDOW(w), gCfg.x, gCfg.y);
	}
	x11SkipTaskbar(GTK_WINDOW(w), TRUE);
	x11KeepAbove(GTK_WINDOW(w), gCfg.onTop);
	if (!at && GDK_IS_TOPLEVEL(s)) g_signal_connect(s, "notify::state", G_CALLBACK(onState), NULL);
}

/* A widget window: the drawing and what the mouse does on it. at: where a copy goes (it owns
 * the two numbers), NULL for the widget itself. */
static GtkWindow* widgetWindow(int* at)
{
	GtkWindow* w = GTK_WINDOW(gtk_application_window_new(gApp));
	GtkWidget* area = gtk_drawing_area_new();
	GtkGesture *left = gtk_gesture_click_new(), *right = gtk_gesture_click_new();
	GtkEventController* motion = gtk_event_controller_motion_new();
	char* icon = iconName();

	gtk_widget_add_css_class(GTK_WIDGET(w), "faro");
	gtk_window_set_title(w, "Faro");
	gtk_window_set_decorated(w, FALSE);
	gtk_window_set_resizable(w, FALSE);
	gtk_window_set_icon_name(w, icon);
	g_free(icon);
	if (at) g_object_set_data_full(G_OBJECT(w), "faro-at", at, g_free);

	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), draw, NULL, NULL);
	gtk_window_set_child(w, area);
	redraw(area);

	gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(left), GDK_BUTTON_PRIMARY);
	g_signal_connect(left, "pressed", G_CALLBACK(onPress), NULL);
	g_signal_connect(left, "released", G_CALLBACK(onRelease), NULL);
	gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(left));
	gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right), GDK_BUTTON_SECONDARY);
	g_signal_connect(right, "pressed", G_CALLBACK(onRightClick), NULL);
	gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(right));
	g_signal_connect(motion, "motion", G_CALLBACK(onMotion), NULL);
	g_signal_connect(motion, "leave", G_CALLBACK(onLeave), NULL);
	gtk_widget_add_controller(area, motion);
	gtk_widget_set_has_tooltip(area, TRUE);
	g_signal_connect(area, "query-tooltip", G_CALLBACK(onTooltip), NULL);
	g_signal_connect(w, "map", G_CALLBACK(onMap), NULL);
	return w;
}

/* Each copy stands where it was left on its screen (remembered per screen, by the screen's place
 * on the desktop); on a screen it has not been moved on yet, where the widget stands on its own
 * screen, measured from the screen's corner. Always kept inside the screen. Only on X11: Wayland
 * does not let a program place its windows. */
void syncScreens(void)
{
	GListModel* list = gdk_display_get_monitors(gdk_display_get_default());
	GdkRectangle here;
	int mx, my;

	for (int i = 0; i < gCopies; i++) gtk_window_destroy(gCopy[i]);
	gCopies = 0;
	if (!gWidget || !gCfg.everyScreen || !x11Position(gWidget, &mx, &my) || !screenAt(mx, my, &here)) return;
	for (guint i = 0; i < g_list_model_get_n_items(list) && gCopies < MAX_COPIES; i++)
	{
		GdkMonitor* m = g_list_model_get_item(list, i);
		GdkRectangle g;
		char* key;
		const char* kept;
		int* at, x, y, w, h;

		gdk_monitor_get_geometry(m, &g);
		g_object_unref(m);
		if (g.x == here.x && g.y == here.y) continue;
		key = screenKey(&g);
		kept = g_hash_table_lookup(gCfg.screens, key);
		if (!kept || sscanf(kept, "%d %d", &x, &y) != 2) { x = g.x + (mx - here.x); y = g.y + (my - here.y); }
		w = (int)ceil(widgetWidth() * screenSize(&g) / 100.0);      /* its size on that screen */
		h = (int)ceil(widgetHeight() * screenSize(&g) / 100.0);
		at = g_new(int, 2);
		at[0] = CLAMP(x, g.x, g.x + MAX(g.width - w, 0));
		at[1] = CLAMP(y, g.y, g.y + MAX(g.height - h, 0));
		gCopy[gCopies] = widgetWindow(at);
		g_object_set_data_full(G_OBJECT(gCopy[gCopies]), "faro-screen", key, g_free);
		gtk_window_present(gCopy[gCopies++]);
	}
}

/* Back where a first start puts it, near the top right corner of its screen, and the copies
 * likewise: for a widget lost out of sight. */
void resetPosition(void)
{
	GdkRectangle g;
	int x, y;

	g_hash_table_remove_all(gCfg.screens);
	gtk_window_unminimize(gWidget);
	if (!x11Position(gWidget, &x, &y) || !screenAt(x, y, &g))
	{
		GdkMonitor* m = g_list_model_get_item(gdk_display_get_monitors(gdk_display_get_default()), 0);
		if (!m) return;
		gdk_monitor_get_geometry(m, &g);
		g_object_unref(m);
	}
	gCfg.x = g.x + MAX(g.width - (int)ceil(widgetWidth() * zoomOf(gArea)) - 40, 0);
	gCfg.y = g.y + 40;
	x11Place(gWidget, gCfg.x, gCfg.y);
	configSave();
	syncScreens();
}

static void screensChanged(GListModel* list, guint pos, guint removed, guint added, gpointer data)
{
	(void)list; (void)pos; (void)removed; (void)added; (void)data;
	syncScreens();
}

/* The copies are made once the widget is on the screen, where its place can be read. */
static gboolean firstScreens(gpointer data)
{
	(void)data;
	syncScreens();
	return G_SOURCE_REMOVE;
}

static void buildWidget(void)
{
	GtkCssProvider* css = gtk_css_provider_new();

	/* a transparent window: the panel itself is painted by draw.c */
	gtk_css_provider_load_from_string(css, "window.faro, window.faro > * { background: transparent; box-shadow: none; }");
	gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
	                                           GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(css);

	gWidget = widgetWindow(NULL);
	gArea = gtk_window_get_child(gWidget);
	applyIcon();
	gtk_window_present(gWidget);
	g_signal_connect(gdk_display_get_monitors(gdk_display_get_default()), "items-changed", G_CALLBACK(screensChanged), NULL);
	g_timeout_add(500, firstScreens, NULL);
}

/* ------------------------------------------------------------------ messages */

void showMessage(GtkWindow* parent, const char* text)
{
	GtkAlertDialog* d = gtk_alert_dialog_new("%s", text);
	gtk_alert_dialog_show(d, parent ? parent : gWidget);
	g_object_unref(d);
}

typedef struct { void (*answer)(int, gpointer); gpointer data; } Ask;

static void asked(GObject* src, GAsyncResult* res, gpointer data)
{
	Ask* a = data;
	int i = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, NULL);
	a->answer(i, a->data);
	g_free(a);
}

void ask(GtkWindow* parent, const char* text, const char* const* buttons, void (*answer)(int, gpointer), gpointer data)
{
	GtkAlertDialog* d = gtk_alert_dialog_new("%s", text);
	Ask* a = g_new0(Ask, 1);
	int n = 0;

	while (buttons[n]) n++;
	a->answer = answer;
	a->data = data;
	gtk_alert_dialog_set_buttons(d, buttons);
	gtk_alert_dialog_set_default_button(d, n - 1);
	gtk_alert_dialog_set_cancel_button(d, -1);
	gtk_alert_dialog_choose(d, parent ? parent : gWidget, NULL, asked, a);
	g_object_unref(d);
}

void openUri(const char* uri)
{
	GtkUriLauncher* l = gtk_uri_launcher_new(uri);
	gtk_uri_launcher_launch(l, gWidget, NULL, NULL, NULL);
	g_object_unref(l);
}

static void aboutClose(GtkButton* b, gpointer w) { (void)b; gtk_window_destroy(GTK_WINDOW(w)); }

/* The version, the licence and the project page, in a window of its own. */
void aboutWindow(GtkWindow* parent)
{
	static GtkWindow* about;
	GtkWidget *root, *side, *icon, *title, *body, *ok;
	char *name, *head, *escaped, *tail, **parts, *markup;

	if (about) { gtk_window_present(about); return; }
	about = GTK_WINDOW(gtk_window_new());
	g_object_add_weak_pointer(G_OBJECT(about), (gpointer*)&about);
	gtk_window_set_title(about, T(S_MENU_ABOUT));
	if (parent) gtk_window_set_transient_for(about, parent);
	gtk_window_set_default_size(about, 540, -1);
	root = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
	setMargins(root, 20, 18, 16);
	name = iconName();
	icon = gtk_image_new_from_icon_name(name);
	g_free(name);
	gtk_image_set_pixel_size(GTK_IMAGE(icon), 64);
	gtk_widget_set_valign(icon, GTK_ALIGN_START);
	gtk_box_append(GTK_BOX(root), icon);
	side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	gtk_widget_set_hexpand(side, TRUE);
	head = g_strdup_printf("Faro %s", FARO_VERSION_STR);
	title = gtk_label_new(head);
	g_free(head);
	gtk_label_set_xalign(GTK_LABEL(title), 0);
	gtk_widget_add_css_class(title, "title-3");
	gtk_box_append(GTK_BOX(side), title);
	/* the text is escaped as it is; only the address becomes a link */
	parts = g_strsplit(T(S_ABOUT_BODY), "%s", 2);
	escaped = g_markup_escape_text(parts[0], -1);
	tail = g_markup_escape_text(parts[1] ? parts[1] : "", -1);
	markup = g_strdup_printf(parts[1] ? "%s<a href=\"https://" FARO_REPO_STR "\">" FARO_REPO_STR "</a>%s" : "%s%s", escaped, tail);
	body = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(body), markup);
	gtk_label_set_wrap(GTK_LABEL(body), TRUE);
	gtk_label_set_xalign(GTK_LABEL(body), 0);
	gtk_widget_set_vexpand(body, TRUE);
	gtk_widget_set_valign(body, GTK_ALIGN_START);
	gtk_box_append(GTK_BOX(side), body);
	ok = gtk_button_new_with_label(T(S_BTN_OK));
	gtk_widget_set_halign(ok, GTK_ALIGN_END);
	gtk_widget_add_css_class(ok, "suggested-action");
	g_signal_connect(ok, "clicked", G_CALLBACK(aboutClose), about);
	gtk_box_append(GTK_BOX(side), ok);
	gtk_box_append(GTK_BOX(root), side);
	gtk_window_set_child(about, root);
	gtk_window_set_default_widget(about, ok);
	layoutLimit(about);
	gtk_window_present(about);
	g_free(markup);
	g_free(tail);
	g_free(escaped);
	g_strfreev(parts);
}

void openSettings(void) { settingsWindow(); }

/* ------------------------------------------------------------------ actions and start */

static void act(GSimpleAction* a, GVariant* p, gpointer data)
{
	const char* n = g_action_get_name(G_ACTION(a));

	(void)data;
	if (!strcmp(n, "refresh")) measureAll();
	else if (!strcmp(n, "settings")) openSettings();
	else if (!strcmp(n, "updates")) updateCheck(TRUE);
	else if (!strcmp(n, "about")) aboutWindow(NULL);
	else if (!strcmp(n, "quit")) quitFaro();
	else if (!strcmp(n, "resetpos")) resetPosition();
	else if (!strcmp(n, "theme")) setTheme(g_variant_get_int32(p));
	else if (!strcmp(n, "icon")) setIconColour(g_variant_get_int32(p));
	else if (!strcmp(n, "opacity")) setOpacity(g_variant_get_int32(p));
	else if (!strcmp(n, "colours")) setPalette(g_variant_get_int32(p));
	else if (!strcmp(n, "lang")) setLanguage(g_variant_get_int32(p));
}

/* A demo set of computers for the pictures of the user guide: no real names or numbers. */
static void demoData(void)
{
	static const char* const names[3] = { "Studio-PC", "Build-Server", "Laptop" };
	static const char* const plans[3] = { "Max 5x", "Max 20x", "Pro" };
	static const double s5h[3] = { 18, 64, 91 }, week[3] = { 42, 23, 77 };
	gint64 t = now();

	gSrcCount = 3;
	for (int i = 0; i < 3; i++)
	{
		ProbeResult* r = &gUse[i].last;
		memset(&gSrc[i], 0, sizeof gSrc[i]);
		memset(&gUse[i], 0, sizeof gUse[i]);
		gSrc[i].id = newSourceId();
		g_strlcpy(gSrc[i].name, names[i], sizeof gSrc[i].name);
		gSrc[i].kind = i ? KIND_SSH : KIND_LOCAL;
		gSrc[i].port = 22;
		if (i) g_strlcpy(gSrc[i].host, i == 1 ? "build-server.example" : "laptop.example", sizeof gSrc[i].host);
		if (i) g_strlcpy(gSrc[i].user, "user", sizeof gSrc[i].user);
		gUse[i].have = r->hasS5h = r->hasWeek = r->ok = 1;
		r->s5h = s5h[i];
		r->week = week[i];
		r->s5hReset = t + 3600 * (i + 1);
		r->weekReset = t + 86400 * (i + 2);
		gUse[i].goodAt = t - 60 * (i * 2);
		g_strlcpy(r->plan, plans[i], sizeof r->plan);
		if (i < 2)
		{
			r->nModels = 1;
			g_strlcpy(r->model[0].name, "Fable", sizeof r->model[0].name);
			r->model[0].pct = i ? 12 : 31;
			r->model[0].reset = r->weekReset;
		}
	}
	gUse[2].last.loginEnds = t + 2 * 86400;
	gPing.enabled = 1;
	gPing.days = WORKDAYS;
	gPing.workFrom = 9 * 60;
	gPing.workTo = 18 * 60;
	pingSuggest(&gPing);
}

static void activate(GtkApplication* app, gpointer data)
{
	static const GActionEntry actions[] = {
		{ "refresh", act, NULL, NULL, NULL, { 0 } }, { "settings", act, NULL, NULL, NULL, { 0 } },
		{ "updates", act, NULL, NULL, NULL, { 0 } }, { "about", act, NULL, NULL, NULL, { 0 } },
		{ "quit", act, NULL, NULL, NULL, { 0 } }, { "resetpos", act, NULL, NULL, NULL, { 0 } }, { "theme", act, "i", NULL, NULL, { 0 } },
		{ "icon", act, "i", NULL, NULL, { 0 } }, { "lang", act, "i", NULL, NULL, { 0 } },
		{ "opacity", act, "i", NULL, NULL, { 0 } }, { "colours", act, "i", NULL, NULL, { 0 } },
	};

	(void)data;
	if (gWidget) { gtk_window_unminimize(gWidget); gtk_window_present(gWidget); return; }   /* a second start */
	g_action_map_add_action_entries(G_ACTION_MAP(app), actions, G_N_ELEMENTS(actions), NULL);
	buildWidget();
	if (gOpenSettings) openSettings();
	if (gDemo) return;
	setAutoStart(gCfg.autoStart);
	measureAll();
	restartTimer();
	g_timeout_add_seconds(60, onMinute, NULL);
	askUpdatesOnce();
	updateInit();
}

static int optionLang(const char* v)
{
	if (!g_ascii_strcasecmp(v, "jp") || !g_ascii_strcasecmp(v, "ja")) return LANG_JP;
	if (!g_ascii_strcasecmp(v, "es")) return LANG_ES;
	if (!g_ascii_strcasecmp(v, "en")) return LANG_EN;
	return -1;
}

static int optionTheme(const char* v)
{
	static const char* const names[THEME_COUNT] = { "night", "ocean", "paper", "sand", "retro-dark", "retro-light",
	                                               "contrast-black", "contrast-white" };
	for (int k = 0; k < THEME_COUNT; k++)
		if (!g_ascii_strcasecmp(v, names[k])) return k;
	return -1;
}

/* The options that are kept for next time. A Faro already running has the settings in memory and
 * writes them whole, so it is the one that takes them; without one, they are saved here. */
static void keepOptions(gboolean lang, gboolean theme, gboolean opacity, gboolean palette)
{
	GActionGroup* running = G_ACTION_GROUP(gApp);

	if (gDemo || !(lang || theme || opacity || palette)) return;
	if (!g_application_register(G_APPLICATION(gApp), NULL, NULL) || !g_application_get_is_remote(G_APPLICATION(gApp))) { configSave(); return; }
	if (lang) g_action_group_activate_action(running, "lang", g_variant_new_int32(gCfg.lang));
	if (theme) g_action_group_activate_action(running, "theme", g_variant_new_int32(gCfg.theme));
	if (opacity) g_action_group_activate_action(running, "opacity", g_variant_new_int32(gCfg.opacity));
	if (palette) g_action_group_activate_action(running, "colours", g_variant_new_int32(gCfg.palette));
}

int main(int argc, char** argv)
{
	char *lang = NULL, *theme = NULL, *picture = NULL;
	int opacity = -1, palette = -1;
	gboolean selftest = FALSE, version = FALSE, ping = FALSE;
	GOptionEntry opts[] = {
		{ "lang", 0, 0, G_OPTION_ARG_STRING, &lang, "Language of the interface: en, ja or es", "LANG" },
		{ "theme", 0, 0, G_OPTION_ARG_STRING, &theme, "Colours: night, ocean, paper, sand, retro-dark, retro-light, contrast-black or contrast-white", "THEME" },
		{ "opacity", 0, 0, G_OPTION_ARG_INT, &opacity, "The background's opacity, 20 to 100 (solid); 0 for the theme's", "PERCENT" },
		{ "colours", 0, 0, G_OPTION_ARG_INT, &palette, "The colour set for low, middle and high use: 1 to 6; 0 for the theme's", "N" },
		{ "settings", 0, 0, G_OPTION_ARG_NONE, &gOpenSettings, "Open the settings window as Faro starts", NULL },
		{ "demo", 0, 0, G_OPTION_ARG_NONE, &gDemo, "Show invented computers; measure and save nothing", NULL },
		{ "picture", 0, 0, G_OPTION_ARG_FILENAME, &picture, "Draw the widget with invented computers to a PNG and exit", "FILE" },
		{ "ping", 0, 0, G_OPTION_ARG_NONE, &ping, "Send the session ping if no 5-hour window is open, and exit (run by cron)", NULL },
		{ "selftest", 0, 0, G_OPTION_ARG_NONE, &selftest, "Run the self-test and exit", NULL },
		{ "version", 0, 0, G_OPTION_ARG_NONE, &version, "Print the version and exit", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL },
	};
	GOptionContext* ctx = g_option_context_new(NULL);
	GError* e = NULL;
	int status;

	g_option_context_add_main_entries(ctx, opts, NULL);
	if (!g_option_context_parse(ctx, &argc, &argv, &e)) { g_printerr("faro: %s\n", e->message); return 2; }
	g_option_context_free(ctx);
	if (version) { g_print("Faro %s\n", FARO_VERSION_STR); return 0; }

	configLoad();
	lastLoad();
	if (selftest) return runSelfTest();
	if (ping) return runPing();
	if (lang && optionLang(lang) >= 0) gCfg.lang = optionLang(lang);
	if (theme && optionTheme(theme) >= 0) gCfg.theme = optionTheme(theme);
	if (opacity >= 0) gCfg.opacity = clampOpacity(opacity);
	if (palette >= 0) gCfg.palette = CLAMP(palette, 0, PALETTE_COUNT - 1);
	if (picture || gDemo) { gDemo = TRUE; demoData(); }
	if (picture) return drawWidgetToPng(picture, 2.0) ? 0 : 1;
	netSetAgent();

	/* one Faro per session (a second start shows the first one); a demo runs beside it */
	gApp = gtk_application_new(APP_ID, gDemo ? G_APPLICATION_NON_UNIQUE : G_APPLICATION_DEFAULT_FLAGS);
	g_signal_connect(gApp, "activate", G_CALLBACK(activate), NULL);
	keepOptions(lang && optionLang(lang) >= 0, theme && optionTheme(theme) >= 0, opacity >= 0, palette >= 0);
	status = g_application_run(G_APPLICATION(gApp), 1, argv);
	g_object_unref(gApp);
	updateRelaunch();
	return status;
}
