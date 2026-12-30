/**
  layout.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  What the windows (Settings, a computer, Session pings, About) share: their labels and
  margins, and resizing. Each opens at its designed size, which is also its smallest, so no text
  is ever squeezed; it grows by a third at most (past that a window is only empty space around
  stretched controls), and never past its screen. GTK keeps the smallest size on any desktop;
  the largest is a hint to the X11 window manager, which applies it to every border and corner.
  Wayland has no such hint: there the compositor decides how large a window may grow.
**/

#include "faro.h"

#define GROW_MAX 135                    /* the largest size, in percent of the designed one */

GtkWidget* label(const char* text, gboolean bold, gboolean dim)
{
	GtkWidget* l = gtk_label_new(text);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_wrap(GTK_LABEL(l), TRUE);
	if (bold) gtk_widget_add_css_class(l, "heading");
	if (dim) gtk_widget_add_css_class(l, "dim-label");
	return l;
}

void setMargins(GtkWidget* w, int side, int top, int bottom)
{
	gtk_widget_set_margin_start(w, side);
	gtk_widget_set_margin_end(w, side);
	gtk_widget_set_margin_top(w, top);
	gtk_widget_set_margin_bottom(w, bottom);
}

void layoutLargest(int w, int h, int sw, int sh, int* maxW, int* maxH)
{
	*maxW = MAX(MIN(w * GROW_MAX / 100, sw), MIN(w, sw));
	*maxH = MAX(MIN(h * GROW_MAX / 100, sh), MIN(h, sh));
}

static GdkMonitor* monitorOf(GtkWindow* w)
{
	GdkSurface* s = gtk_native_get_surface(GTK_NATIVE(w));
	GdkDisplay* d = gdk_display_get_default();
	GdkMonitor* m = s ? gdk_display_get_monitor_at_surface(d, s) : NULL;

	if (!m)
	{
		GListModel* all = gdk_display_get_monitors(d);
		if (g_list_model_get_n_items(all)) { m = g_list_model_get_item(all, 0); g_object_unref(m); }
	}
	return m;
}

/* GTK gives the window manager the smallest size (its own, with the window's frame and shadow)
 * whenever it works the window's size out again, and that replaces the whole hint: once it is
 * done (an idle call of low priority runs after its frame), the largest size is put back. */
static gboolean putLargest(gpointer data)
{
	GtkWindow* w = data;
	GdkMonitor* m = gtk_widget_get_mapped(GTK_WIDGET(w)) ? monitorOf(w) : NULL;

	g_object_set_data(G_OBJECT(w), "layout-pending", NULL);
	if (m)
	{
		GdkRectangle g;
		gdk_monitor_get_geometry(m, &g);
		x11LargestSize(w, g.width, g.height);
	}
	g_object_unref(w);
	return G_SOURCE_REMOVE;
}

static void onLayout(GdkSurface* s, int width, int height, gpointer data)
{
	GtkWindow* w = data;

	(void)s; (void)width; (void)height;
	if (g_object_get_data(G_OBJECT(w), "layout-pending")) return;
	g_object_set_data(G_OBJECT(w), "layout-pending", GINT_TO_POINTER(1));
	g_idle_add_full(G_PRIORITY_LOW, putLargest, g_object_ref(w), NULL);
}

/* At its first showing: the designed size becomes the smallest one (cut to the screen, for a
 * small one). */
static void onMap(GtkWidget* widget, gpointer data)
{
	GtkWindow* w = GTK_WINDOW(widget);
	GtkWidget* child = gtk_window_get_child(w);
	GdkMonitor* m = monitorOf(w);
	int dw = 0, dh = 0, natH = 0;

	(void)data;
	if (!child || g_object_get_data(G_OBJECT(w), "layout-done")) return;
	g_object_set_data(G_OBJECT(w), "layout-done", GINT_TO_POINTER(1));
	gtk_window_get_default_size(w, &dw, &dh);
	if (dw <= 0) gtk_widget_measure(child, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &dw, NULL, NULL);
	gtk_widget_measure(child, GTK_ORIENTATION_VERTICAL, dw, NULL, &natH, NULL, NULL);
	if (m)
	{
		GdkRectangle g;
		gdk_monitor_get_geometry(m, &g);
		dw = MIN(dw, g.width);
		natH = MIN(natH, g.height);
	}
	gtk_widget_set_size_request(widget, dw, natH);
	g_signal_connect_object(gtk_native_get_surface(GTK_NATIVE(w)), "layout", G_CALLBACK(onLayout), w, 0);
}

void layoutLimit(GtkWindow* w)
{
	gtk_window_set_resizable(w, TRUE);
	g_signal_connect(w, "map", G_CALLBACK(onMap), NULL);
}
