/**
  x11.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  What GTK 4 leaves to the window system: where the widget stands, and whether it stays above
  the other windows. On X11 both are asked of the window manager the standard way (EWMH); on
  Wayland a program cannot place its own windows, and these calls do nothing.
**/

/* GTK 4.18 marks its X11 calls deprecated; they are still the only way to reach an X11 window,
 * and the Wayland side needs none of them. */
#define GDK_DISABLE_DEPRECATION_WARNINGS
#include "faro.h"

#ifdef GDK_WINDOWING_X11
#include <gdk/x11/gdkx.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>

static gboolean x11(GtkWindow* w, Display** d, Window* xid)
{
	GdkSurface* s = gtk_native_get_surface(GTK_NATIVE(w));
	if (!s || !GDK_IS_X11_SURFACE(s)) return FALSE;
	*d = GDK_SURFACE_XDISPLAY(s);
	*xid = gdk_x11_surface_get_xid(s);
	return TRUE;
}

/* _NET_WM_STATE add or remove, as a client message to the root window (EWMH). */
static void wmState(GtkWindow* w, const char* state, gboolean on)
{
	Display* d;
	Window xid;
	XEvent e;

	if (!x11(w, &d, &xid)) return;
	memset(&e, 0, sizeof e);
	e.xclient.type = ClientMessage;
	e.xclient.window = xid;
	e.xclient.message_type = XInternAtom(d, "_NET_WM_STATE", False);
	e.xclient.format = 32;
	e.xclient.data.l[0] = on ? 1 : 0;
	e.xclient.data.l[1] = (long)XInternAtom(d, state, False);
	e.xclient.data.l[3] = 1;            /* a normal application */
	XSendEvent(d, DefaultRootWindow(d), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
	XFlush(d);
}

void x11Place(GtkWindow* w, int x, int y)
{
	Display* d;
	Window xid;

	if (!x11(w, &d, &xid)) return;
	XMoveWindow(d, xid, x, y);
	XFlush(d);
}

gboolean x11Position(GtkWindow* w, int* x, int* y)
{
	Display* d;
	Window xid, child;

	if (!x11(w, &d, &xid)) return FALSE;
	return XTranslateCoordinates(d, xid, DefaultRootWindow(d), 0, 0, x, y, &child) != 0;
}

void x11KeepAbove(GtkWindow* w, gboolean above) { wmState(w, "_NET_WM_STATE_ABOVE", above); }

void x11LargestSize(GtkWindow* w, int sw, int sh)
{
	Display* d;
	Window xid;
	XSizeHints* h;
	long supplied = 0;
	int maxW, maxH;

	if (!x11(w, &d, &xid) || !(h = XAllocSizeHints())) return;
	if (XGetWMNormalHints(d, xid, h, &supplied) && (h->flags & PMinSize))
	{
		layoutLargest(h->min_width, h->min_height, sw, sh, &maxW, &maxH);
		if (!(h->flags & PMaxSize) || h->max_width != maxW || h->max_height != maxH)
		{
			h->flags |= PMaxSize;
			h->max_width = maxW;
			h->max_height = maxH;
			XSetWMNormalHints(d, xid, h);
			XFlush(d);
		}
	}
	XFree(h);
}
void x11SkipTaskbar(GtkWindow* w, gboolean skip) { wmState(w, "_NET_WM_STATE_SKIP_TASKBAR", skip); }

#else

void x11Place(GtkWindow* w, int x, int y) { (void)w; (void)x; (void)y; }
gboolean x11Position(GtkWindow* w, int* x, int* y) { (void)w; (void)x; (void)y; return FALSE; }
void x11KeepAbove(GtkWindow* w, gboolean above) { (void)w; (void)above; }
void x11SkipTaskbar(GtkWindow* w, gboolean skip) { (void)w; (void)skip; }
void x11LargestSize(GtkWindow* w, int sw, int sh) { (void)w; (void)sw; (void)sh; }

#endif
