/**
  settings.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  The Settings window and the window that adds or edits one computer, made of standard GTK
  widgets so they follow the keyboard, the screen reader and the desktop's theme. Every change
  applies at once: there is nothing to save.
**/

#include "faro.h"

#include <stdlib.h>

static const int INTERVALS[] = { 1, 2, 5, 10, 15, 30, 60 };
static const int SIZES[] = { 75, 90, 100, 110, 125, 150, 175, 200 };   /* percent, per screen */
static const int BACKS[] = { 0, 100, 90, 80, 70, 60, 50, 40, 30 };   /* 0: as the theme; 100: solid */

static GtkWindow* gSet;                 /* the Settings window, when open */
static GtkWidget* gList;
static GtkWidget *gBtnEdit, *gBtnRemove, *gBtnUp, *gBtnDown, *gBtnAdd;
static GtkWidget *gTheme, *gIcon;
static GtkWidget *gScreen, *gSize;       /* the screen whose size is shown, and that size */
static int gSetLang = -1;               /* the language the window was built in */
static gboolean gFilling;               /* the window is setting its own controls: no feedback */

/* What a control of the window is for, as its signal handlers receive it. */
enum { LIST_ADD, LIST_EDIT, LIST_REMOVE, LIST_UP, LIST_DOWN };
enum { DROP_LANG, DROP_THEME, DROP_ICON, DROP_INTERVAL, DROP_SCREEN, DROP_SIZE, DROP_BACK, DROP_PALETTE };
enum { CHECK_AUTOSTART, CHECK_ONTOP, CHECK_SCREENS, CHECK_UPDATES, CHECK_COUNT };

/* ------------------------------------------------------------------ building blocks */

/* The name of a setting beside its control: one line, so a Japanese name is not broken up character by
 * character when the window works out its height. */
static GtkWidget* settingName(const char* text)
{
	GtkWidget* l = label(text, FALSE, FALSE);
	gtk_label_set_wrap(GTK_LABEL(l), FALSE);
	return l;
}

static GtkWidget* dropdown(const char* const* items, int selected)
{
	GtkWidget* d = gtk_drop_down_new_from_strings(items);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(d), (guint)selected);
	return d;
}

/* The index of the step nearest to v: faro.ini or the command line may give a number that the
 * window does not offer. */
static int nearest(const int* steps, int n, int v)
{
	int best = 0;

	for (int i = 1; i < n; i++)
		if (abs(steps[i] - v) < abs(steps[best] - v)) best = i;
	return best;
}

static GtkWidget* box(GtkOrientation o, int spacing) { return gtk_box_new(o, spacing); }

static void percent(gboolean has, double v, char* out, int cap)
{
	if (has) g_snprintf(out, cap, "%.0f %%", v);
	else g_strlcpy(out, "\xE2\x80\x94", cap);
}

/* " · Fable 12 %" for each model limit, after what out already has. */
static void modelsText(const ProbeResult* r, char* out, int cap)
{
	for (int k = 0; k < r->nModels; k++)
	{
		size_t len = strlen(out);
		g_snprintf(out + len, cap - len, " \xC2\xB7 %s %.0f %%", r->model[k].name, r->model[k].pct);
	}
}

/* ------------------------------------------------------------------ the list of computers */

static void whereText(const Source* s, char* out, int cap)
{
	if (s->kind == KIND_LOCAL) g_strlcpy(out, T(S_WHERE_LOCAL), cap);
	else if (s->user[0]) g_snprintf(out, cap, s->port != 22 ? "SSH  %s@%s:%d" : "SSH  %s@%s", s->user, s->host, s->port);
	else g_snprintf(out, cap, s->port != 22 ? "SSH  %s:%d" : "SSH  %s", s->host, s->port);
}

static void stateText(int i, char* out, int cap)
{
	const Usage* u = &gUse[i];
	char a[16], b[16];

	if (u->have && !u->errCode)
	{
		percent(u->last.hasS5h, u->last.s5h, a, sizeof a);
		percent(u->last.hasWeek, u->last.week, b, sizeof b);
		g_snprintf(out, cap, T(S_LIST_STATE), a, b);
		modelsText(&u->last, out, cap);
	}
	else sourceStatus(i, out, cap);
}

static int selected(void)
{
	GtkListBoxRow* r = gList ? gtk_list_box_get_selected_row(GTK_LIST_BOX(gList)) : NULL;
	return r ? gtk_list_box_row_get_index(r) : -1;
}

static void enableButtons(void)
{
	int i = selected();

	gtk_widget_set_sensitive(gBtnAdd, gSrcCount < MAX_SOURCES);
	gtk_widget_set_sensitive(gBtnEdit, i >= 0);
	gtk_widget_set_sensitive(gBtnRemove, i >= 0);
	gtk_widget_set_sensitive(gBtnUp, i > 0);
	gtk_widget_set_sensitive(gBtnDown, i >= 0 && i < gSrcCount - 1);
}

static void fillList(int select)
{
	gtk_list_box_remove_all(GTK_LIST_BOX(gList));
	for (int i = 0; i < gSrcCount; i++)
	{
		GtkWidget *row = box(GTK_ORIENTATION_VERTICAL, 2), *line = box(GTK_ORIENTATION_HORIZONTAL, 12);
		char where[220], state[320];

		setMargins(row, 8, 6, 6);
		whereText(&gSrc[i], where, sizeof where);
		stateText(i, state, sizeof state);
		gtk_box_append(GTK_BOX(line), label(gSrc[i].name, TRUE, FALSE));
		gtk_box_append(GTK_BOX(line), label(where, FALSE, TRUE));
		gtk_box_append(GTK_BOX(row), line);
		gtk_box_append(GTK_BOX(row), label(state, FALSE, TRUE));
		gtk_list_box_append(GTK_LIST_BOX(gList), row);
	}
	if (select >= 0 && select < gSrcCount)
		gtk_list_box_select_row(GTK_LIST_BOX(gList), gtk_list_box_get_row_at_index(GTK_LIST_BOX(gList), select));
	enableButtons();
}

/* The list changed: kept in the settings, shown on the widget and here. */
static void sourcesChanged(int select)
{
	configSave();
	relayout();
	if (gSet) fillList(select);
}

static void moveSource(int from, int to)
{
	Source s = gSrc[from];
	Usage u = gUse[from];

	gSrc[from] = gSrc[to]; gUse[from] = gUse[to];
	gSrc[to] = s; gUse[to] = u;
	sourcesChanged(to);
}

static void removeAnswer(int choice, gpointer data)
{
	int i = GPOINTER_TO_INT(data);

	if (choice != 1 || i >= gSrcCount) return;
	memmove(&gSrc[i], &gSrc[i + 1], sizeof(Source) * (gSrcCount - i - 1));
	memmove(&gUse[i], &gUse[i + 1], sizeof(Usage) * (gSrcCount - i - 1));
	gSrcCount--;
	sourcesChanged(i < gSrcCount ? i : gSrcCount - 1);
}

static void removeSource(int i)
{
	const char* buttons[] = { T(S_BTN_CANCEL), T(S_BTN_REMOVE), NULL };
	char* q = TR(S_CONFIRM_REMOVE, gSrc[i].name);
	ask(gSet, q, buttons, removeAnswer, GINT_TO_POINTER(i));
	g_free(q);
}

/* ------------------------------------------------------------------ the editor */

typedef struct {
	GtkWindow* win;
	int index;                          /* the computer being edited, -1 for a new one */
	int testId;
	GtkWidget *name, *local, *ssh, *host, *user, *port, *key, *browse, *system, *test, *result, *sshBox;
} Editor;

static void editorEnable(GtkCheckButton* b, gpointer data)
{
	Editor* ed = data;
	(void)b;
	gtk_widget_set_sensitive(ed->sshBox, gtk_check_button_get_active(GTK_CHECK_BUTTON(ed->ssh)));
}

/* The fields as a Source; FALSE (after saying why) when one is wrong. */
static gboolean editorRead(Editor* ed, Source* s)
{
	memset(s, 0, sizeof *s);
	copyText(s->name, gtk_editable_get_text(GTK_EDITABLE(ed->name)), sizeof s->name);
	g_strstrip(s->name);
	s->kind = gtk_check_button_get_active(GTK_CHECK_BUTTON(ed->ssh)) ? KIND_SSH : KIND_LOCAL;
	g_strlcpy(s->host, gtk_editable_get_text(GTK_EDITABLE(ed->host)), sizeof s->host);
	g_strlcpy(s->user, gtk_editable_get_text(GTK_EDITABLE(ed->user)), sizeof s->user);
	copyText(s->key, gtk_editable_get_text(GTK_EDITABLE(ed->key)), sizeof s->key);
	g_strstrip(s->host);
	g_strstrip(s->user);
	s->port = atoi(gtk_editable_get_text(GTK_EDITABLE(ed->port)));
	s->os = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(ed->system));

	if (!s->name[0]) { showMessage(ed->win, T(S_ED_NEED_NAME)); return FALSE; }
	if (s->kind == KIND_LOCAL) { s->host[0] = s->user[0] = s->key[0] = 0; s->port = 22; s->os = OS_AUTO; return TRUE; }
	if (!s->host[0]) { showMessage(ed->win, T(S_ED_NEED_HOST)); return FALSE; }
	if (!sshNameValid(s->host, FALSE) || !sshNameValid(s->user, TRUE)) { showMessage(ed->win, T(S_ED_BAD_NAME)); return FALSE; }
	if (s->port < 1 || s->port > 65535) { showMessage(ed->win, T(S_ED_BAD_PORT)); return FALSE; }
	return TRUE;
}

static gboolean sameConnection(const Source* a, const Source* b)
{
	return a->kind == b->kind && !strcmp(a->host, b->host) && !strcmp(a->user, b->user) && !strcmp(a->key, b->key) &&
	       a->port == b->port && a->os == b->os;
}

static void editorOk(GtkButton* b, gpointer data)
{
	Editor* ed = data;
	Source s;
	int i = ed->index;

	(void)b;
	if (!editorRead(ed, &s)) return;
	if (i < 0)
	{
		if (gSrcCount >= MAX_SOURCES) { gtk_window_destroy(ed->win); return; }
		i = gSrcCount++;
		memset(&gUse[i], 0, sizeof gUse[i]);
		s.id = newSourceId();
	}
	else if (!sameConnection(&s, &gSrc[i]))
	{
		memset(&gUse[i], 0, sizeof gUse[i]);
		s.id = newSourceId();           /* a measurement of the old connection still running is ignored */
	}
	else
	{
		s.id = gSrc[i].id;
		s.osFound = gSrc[i].osFound;
	}
	gSrc[i] = s;
	gtk_window_destroy(ed->win);
	sourcesChanged(i);
	measureAll();
}

static void testDone(ProbeResult* r, gpointer data)
{
	GWeakRef* ref = data;
	GtkWindow* win = g_weak_ref_get(ref);
	Editor* ed = win ? g_object_get_data(G_OBJECT(win), "editor") : NULL;
	char msg[400], why[260], a[16], b[16];

	if (ed && r->id == ed->testId)
	{
		ed->testId = 0;
		gtk_widget_set_sensitive(ed->test, TRUE);
		if (r->ok)
		{
			char* t;
			percent(r->hasS5h, r->s5h, a, sizeof a);
			percent(r->hasWeek, r->week, b, sizeof b);
			g_snprintf(why, sizeof why, T(S_LIST_STATE), a, b);
			modelsText(r, why, sizeof why);
			t = TR(S_ED_TEST_OK, r->plan[0] ? r->plan : "Claude", why);
			g_strlcpy(msg, t, sizeof msg);
			g_free(t);
		}
		else
		{
			char* t;
			describeError(r->errCode, r->errText, why, sizeof why);
			t = TR(S_ED_TEST_FAIL, why);
			g_strlcpy(msg, t, sizeof msg);
			g_free(t);
		}
		gtk_label_set_text(GTK_LABEL(ed->result), msg);
	}
	if (win) g_object_unref(win);
	g_weak_ref_clear(ref);
	g_free(ref);
	g_free(r);
}

static void editorTest(GtkButton* b, gpointer data)
{
	Editor* ed = data;
	GWeakRef* ref;
	Source s;

	(void)b;
	if (!editorRead(ed, &s)) return;
	s.id = ed->testId = newSourceId();
	gtk_label_set_text(GTK_LABEL(ed->result), T(S_ED_TESTING));
	gtk_widget_set_sensitive(ed->test, FALSE);
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, ed->win);      /* the window may be closed before the answer comes */
	probeStart(&s, 0, testDone, ref);
}

static void keyChosen(GObject* src, GAsyncResult* res, gpointer data)
{
	Editor* ed = data;
	GFile* f = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);

	if (!f) return;
	char* path = g_file_get_path(f);
	if (path) gtk_editable_set_text(GTK_EDITABLE(ed->key), path);
	g_free(path);
	g_object_unref(f);
}

static void editorBrowse(GtkButton* b, gpointer data)
{
	Editor* ed = data;
	GtkFileDialog* d = gtk_file_dialog_new();
	char* dir = g_build_filename(g_get_home_dir(), ".ssh", NULL);
	GFile* start = g_file_new_for_path(dir);

	(void)b;
	gtk_file_dialog_set_initial_folder(d, start);
	gtk_file_dialog_open(d, ed->win, NULL, keyChosen, ed);
	g_object_unref(start);
	g_free(dir);
	g_object_unref(d);
}

static void editorCancel(GtkButton* b, gpointer data)
{
	(void)b;
	gtk_window_destroy(((Editor*)data)->win);
}

/* A label above a field, in a vertical box. */
static GtkWidget* field(const char* text, GtkWidget* w)
{
	GtkWidget* b = box(GTK_ORIENTATION_VERTICAL, 4);
	GtkWidget* l = label(text, FALSE, FALSE);
	gtk_label_set_mnemonic_widget(GTK_LABEL(l), w);
	gtk_box_append(GTK_BOX(b), l);
	gtk_box_append(GTK_BOX(b), w);
	return b;
}

static GtkWidget* entry(const char* text)
{
	GtkWidget* e = gtk_entry_new();
	gtk_editable_set_text(GTK_EDITABLE(e), text);
	return e;
}

static void openEditor(int index)
{
	const char* systems[] = { T(S_OS_AUTO), T(S_OS_WINDOWS), T(S_OS_POSIX), NULL };
	Editor* ed = g_new0(Editor, 1);
	GtkWidget *root = box(GTK_ORIENTATION_VERTICAL, 12), *row, *buttons, *ok, *cancel;
	Source s;
	char port[16];

	if (index >= 0) s = gSrc[index];
	else { memset(&s, 0, sizeof s); s.kind = KIND_SSH; s.port = 22; }
	ed->index = index;
	ed->win = GTK_WINDOW(gtk_window_new());
	g_object_set_data_full(G_OBJECT(ed->win), "editor", ed, g_free);
	gtk_window_set_title(ed->win, T(index >= 0 ? S_ED_TITLE_EDIT : S_ED_TITLE_ADD));
	gtk_window_set_transient_for(ed->win, gSet);
	gtk_window_set_modal(ed->win, TRUE);
	gtk_window_set_default_size(ed->win, 540, -1);
	setMargins(root, 20, 18, 18);

	ed->name = entry(s.name);
	gtk_entry_set_max_length(GTK_ENTRY(ed->name), 63);
	gtk_box_append(GTK_BOX(root), field(T(S_ED_NAME), ed->name));

	gtk_box_append(GTK_BOX(root), label(T(S_ED_WHERE), TRUE, FALSE));
	ed->local = gtk_check_button_new_with_label(T(S_ED_LOCAL));
	ed->ssh = gtk_check_button_new_with_label(T(S_ED_SSH));
	gtk_check_button_set_group(GTK_CHECK_BUTTON(ed->ssh), GTK_CHECK_BUTTON(ed->local));
	gtk_check_button_set_active(GTK_CHECK_BUTTON(s.kind == KIND_SSH ? ed->ssh : ed->local), TRUE);
	gtk_box_append(GTK_BOX(root), ed->local);
	gtk_box_append(GTK_BOX(root), ed->ssh);

	ed->sshBox = box(GTK_ORIENTATION_VERTICAL, 10);
	gtk_widget_set_margin_start(ed->sshBox, 24);
	row = box(GTK_ORIENTATION_HORIZONTAL, 10);
	ed->host = entry(s.host);
	ed->user = entry(s.user);
	g_snprintf(port, sizeof port, "%d", s.port ? s.port : 22);
	ed->port = entry(port);
	gtk_editable_set_width_chars(GTK_EDITABLE(ed->port), 6);
	gtk_widget_set_hexpand(ed->host, TRUE);
	gtk_box_append(GTK_BOX(row), field(T(S_ED_HOST), ed->host));
	gtk_widget_set_hexpand(gtk_widget_get_first_child(row), TRUE);
	gtk_box_append(GTK_BOX(row), field(T(S_ED_USER), ed->user));
	gtk_box_append(GTK_BOX(row), field(T(S_ED_PORT), ed->port));
	gtk_box_append(GTK_BOX(ed->sshBox), row);
	row = box(GTK_ORIENTATION_HORIZONTAL, 10);
	ed->key = entry(s.key);
	gtk_widget_set_hexpand(ed->key, TRUE);
	ed->browse = gtk_button_new_with_label(T(S_ED_BROWSE));
	gtk_widget_set_valign(ed->browse, GTK_ALIGN_END);
	gtk_box_append(GTK_BOX(row), field(T(S_ED_KEY), ed->key));
	gtk_widget_set_hexpand(gtk_widget_get_first_child(row), TRUE);
	gtk_box_append(GTK_BOX(row), ed->browse);
	gtk_box_append(GTK_BOX(ed->sshBox), row);
	ed->system = dropdown(systems, s.os);
	gtk_widget_set_halign(ed->system, GTK_ALIGN_START);
	gtk_box_append(GTK_BOX(ed->sshBox), field(T(S_ED_SYSTEM), ed->system));
	gtk_box_append(GTK_BOX(ed->sshBox), label(T(S_ED_SSH_HELP), FALSE, TRUE));
	gtk_box_append(GTK_BOX(root), ed->sshBox);

	row = box(GTK_ORIENTATION_HORIZONTAL, 12);
	ed->test = gtk_button_new_with_label(T(S_ED_TEST));
	gtk_widget_set_valign(ed->test, GTK_ALIGN_START);
	ed->result = label("", FALSE, FALSE);
	gtk_label_set_selectable(GTK_LABEL(ed->result), TRUE);
	gtk_widget_set_hexpand(ed->result, TRUE);
	gtk_box_append(GTK_BOX(row), ed->test);
	gtk_box_append(GTK_BOX(row), ed->result);
	gtk_box_append(GTK_BOX(root), row);

	buttons = box(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(buttons, GTK_ALIGN_END);
	cancel = gtk_button_new_with_label(T(S_BTN_CANCEL));
	ok = gtk_button_new_with_label(T(S_BTN_OK));
	gtk_widget_add_css_class(ok, "suggested-action");
	gtk_box_append(GTK_BOX(buttons), cancel);
	gtk_box_append(GTK_BOX(buttons), ok);
	gtk_box_append(GTK_BOX(root), buttons);

	g_signal_connect(ed->ssh, "toggled", G_CALLBACK(editorEnable), ed);
	g_signal_connect(ed->browse, "clicked", G_CALLBACK(editorBrowse), ed);
	g_signal_connect(ed->test, "clicked", G_CALLBACK(editorTest), ed);
	g_signal_connect(ok, "clicked", G_CALLBACK(editorOk), ed);
	g_signal_connect(cancel, "clicked", G_CALLBACK(editorCancel), ed);
	gtk_window_set_default_widget(ed->win, ok);
	gtk_entry_set_activates_default(GTK_ENTRY(ed->name), TRUE);
	editorEnable(NULL, ed);
	gtk_window_set_child(ed->win, root);
	layoutLimit(ed->win);
	gtk_window_present(ed->win);
}

/* ------------------------------------------------------------------ the Settings window */

static void onListButton(GtkButton* b, gpointer data)
{
	int which = GPOINTER_TO_INT(data), i = selected();

	(void)b;
	switch (which)
	{
	case LIST_ADD: openEditor(-1); break;
	case LIST_EDIT: if (i >= 0) openEditor(i); break;
	case LIST_REMOVE: if (i >= 0) removeSource(i); break;
	case LIST_UP: if (i > 0) moveSource(i, i - 1); break;
	case LIST_DOWN: if (i >= 0 && i < gSrcCount - 1) moveSource(i, i + 1); break;
	}
}

static void onRowActivated(GtkListBox* l, GtkListBoxRow* r, gpointer data)
{
	(void)l; (void)data;
	openEditor(gtk_list_box_row_get_index(r));
}

static void onSelected(GtkListBox* l, GtkListBoxRow* r, gpointer data)
{
	(void)l; (void)r; (void)data;
	enableButtons();
}

/* The screen chosen in Settings: its place on the desktop, from the display's list of monitors. */
static gboolean chosenScreen(GdkRectangle* g)
{
	GdkMonitor* m;
	if (!gScreen) return FALSE;
	m = g_list_model_get_item(gdk_display_get_monitors(gdk_display_get_default()),
	                          gtk_drop_down_get_selected(GTK_DROP_DOWN(gScreen)));
	if (!m) return FALSE;
	gdk_monitor_get_geometry(m, g);
	g_object_unref(m);
	return TRUE;
}

/* The size of the screen chosen. */
static void showScreenSize(void)
{
	GdkRectangle g;

	if (!chosenScreen(&g)) return;
	gFilling = TRUE;
	gtk_drop_down_set_selected(GTK_DROP_DOWN(gSize), (guint)nearest(SIZES, G_N_ELEMENTS(SIZES), screenSize(&g)));
	gFilling = FALSE;
}

static void onDropdown(GObject* d, GParamSpec* p, gpointer data)
{
	int which = GPOINTER_TO_INT(data), v = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d));

	(void)p;
	if (gFilling) return;
	switch (which)
	{
	case DROP_LANG: setLanguage(v); break;
	case DROP_THEME: setTheme(v); break;
	case DROP_ICON: setIconColour(v); break;
	case DROP_INTERVAL: gCfg.interval = INTERVALS[CLAMP(v, 0, (int)G_N_ELEMENTS(INTERVALS) - 1)]; configSave(); restartTimer(); break;
	case DROP_SCREEN: showScreenSize(); break;
	case DROP_SIZE:
	{
		GdkRectangle g;
		if (chosenScreen(&g)) setScreenSize(&g, SIZES[CLAMP(v, 0, (int)G_N_ELEMENTS(SIZES) - 1)]);
		break;
	}
	case DROP_BACK: setOpacity(BACKS[CLAMP(v, 0, (int)G_N_ELEMENTS(BACKS) - 1)]); break;
	case DROP_PALETTE: setPalette(v); break;
	}
}

static void onCheck(GtkCheckButton* c, gpointer data)
{
	int which = GPOINTER_TO_INT(data);
	gboolean on = gtk_check_button_get_active(c);

	if (gFilling) return;
	switch (which)
	{
	case CHECK_AUTOSTART: gCfg.autoStart = on; setAutoStart(on); break;
	case CHECK_ONTOP: gCfg.onTop = on; x11KeepAbove(gWidget, on); break;
	case CHECK_SCREENS: gCfg.everyScreen = on; break;
	case CHECK_UPDATES: gCfg.checkUpdates = on; gCfg.updatesAsked = 1; break;   /* the answer to the first start's question too */
	}
	configSave();
	if (which == CHECK_ONTOP || which == CHECK_SCREENS) syncScreens();
}

static void onAbout(GtkButton* b, gpointer data) { (void)b; (void)data; aboutWindow(gSet); }
static void onPings(GtkButton* b, gpointer data) { (void)b; (void)data; pingWindow(gSet); }
static void onResetPos(GtkButton* b, gpointer data) { (void)b; (void)data; resetPosition(); }
static void onClose(GtkButton* b, gpointer data) { (void)b; (void)data; gtk_window_destroy(gSet); }

static void onDestroy(GtkWidget* w, gpointer data)
{
	(void)w; (void)data;
	gSet = NULL;
	gList = NULL;
	gScreen = gSize = NULL;
}

static GtkWidget* listButton(const char* text, int which)
{
	GtkWidget* b = gtk_button_new_with_label(text);
	g_signal_connect(b, "clicked", G_CALLBACK(onListButton), GINT_TO_POINTER(which));
	return b;
}

static void buildSettings(void)
{
	const char* langs[] = { T(S_LANG_NAME_EN), T(S_LANG_NAME_JP), T(S_LANG_NAME_ES), NULL };
	const char* themes[THEME_COUNT + 1];
	const char* icons[ICON_COUNT + 1];
	const char* palettes[] = { T(S_BACK_THEME), T(S_PAL_GYR), T(S_PAL_BYR), T(S_PAL_BOR), T(S_PAL_CYM), T(S_PAL_TOP),
	                           T(S_PAL_POR), NULL };
	char* minutes[G_N_ELEMENTS(INTERVALS) + 1];
	char* sizes[G_N_ELEMENTS(SIZES) + 1];
	char* backs[G_N_ELEMENTS(BACKS) + 1];
	char* screens[17];
	GListModel* monitors = gdk_display_get_monitors(gdk_display_get_default());
	guint nScreens = MIN(g_list_model_get_n_items(monitors), G_N_ELEMENTS(screens) - 1);
	int at = widgetScreen();
	GtkWidget *root = box(GTK_ORIENTATION_VERTICAL, 10), *row, *side, *scroll, *grid, *c, *buttons;

	for (int k = 0; k < THEME_COUNT; k++) themes[k] = T(S_THEME_NIGHT + k);
	themes[THEME_COUNT] = NULL;
	for (int k = 0; k < ICON_COUNT; k++) icons[k] = T(S_ICON_NIGHT + k);
	icons[ICON_COUNT] = NULL;
	for (guint k = 0; k < G_N_ELEMENTS(INTERVALS); k++) minutes[k] = TR(S_MINUTES, INTERVALS[k]);
	minutes[G_N_ELEMENTS(INTERVALS)] = NULL;
	for (guint k = 0; k < G_N_ELEMENTS(SIZES); k++) sizes[k] = g_strdup_printf("%d %%", SIZES[k]);
	sizes[G_N_ELEMENTS(SIZES)] = NULL;
	for (guint k = 0; k < G_N_ELEMENTS(BACKS); k++)
		backs[k] = BACKS[k] == 0 ? g_strdup(T(S_BACK_THEME)) : BACKS[k] == 100 ? g_strdup(T(S_BACK_SOLID))
		                         : g_strdup_printf("%d %%", BACKS[k]);
	backs[G_N_ELEMENTS(BACKS)] = NULL;
	/* each screen by its number and its size in pixels (GTK 4 does not say which one is the main one) */
	for (guint k = 0; k < nScreens; k++)
	{
		GdkMonitor* m = g_list_model_get_item(monitors, k);
		GdkRectangle g;
		gdk_monitor_get_geometry(m, &g);
		screens[k] = g_strdup_printf("%u \u00B7 %d \u00D7 %d", k + 1, g.width, g.height);
		g_object_unref(m);
	}
	screens[nScreens] = NULL;

	gFilling = TRUE;
	gSetLang = gCfg.lang;
	gSet = GTK_WINDOW(gtk_window_new());
	gtk_window_set_title(gSet, T(S_SET_TITLE));
	gtk_window_set_default_size(gSet, 680, 600);
	g_signal_connect(gSet, "destroy", G_CALLBACK(onDestroy), NULL);
	setMargins(root, 20, 16, 16);

	gtk_box_append(GTK_BOX(root), label(T(S_SET_COMPUTERS), TRUE, FALSE));
	row = box(GTK_ORIENTATION_HORIZONTAL, 12);
	gList = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(gList), GTK_SELECTION_SINGLE);
	/* a click selects; a double click or Enter edits */
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(gList), FALSE);
	gtk_widget_add_css_class(gList, "boxed-list");
	g_signal_connect(gList, "row-activated", G_CALLBACK(onRowActivated), NULL);
	g_signal_connect(gList, "row-selected", G_CALLBACK(onSelected), NULL);
	scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), gList);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 220);
	gtk_widget_set_hexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(row), scroll);
	side = box(GTK_ORIENTATION_VERTICAL, 6);
	gtk_box_append(GTK_BOX(side), gBtnAdd = listButton(T(S_BTN_ADD), LIST_ADD));
	gtk_box_append(GTK_BOX(side), gBtnEdit = listButton(T(S_BTN_EDIT), LIST_EDIT));
	gtk_box_append(GTK_BOX(side), gBtnRemove = listButton(T(S_BTN_REMOVE), LIST_REMOVE));
	gtk_box_append(GTK_BOX(side), gBtnUp = listButton(T(S_BTN_UP), LIST_UP));
	gtk_box_append(GTK_BOX(side), gBtnDown = listButton(T(S_BTN_DOWN), LIST_DOWN));
	gtk_box_append(GTK_BOX(row), side);
	gtk_box_append(GTK_BOX(root), row);
	gtk_box_append(GTK_BOX(root), label(T(S_SET_ORDER_HINT), FALSE, TRUE));

	gtk_box_append(GTK_BOX(root), label(T(S_SET_GENERAL), TRUE, FALSE));
	grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
	gtk_grid_attach(GTK_GRID(grid), settingName(T(S_SET_LANGUAGE)), 0, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), c = dropdown(langs, gCfg.lang), 1, 0, 1, 1);
	g_signal_connect(c, "notify::selected", G_CALLBACK(onDropdown), GINT_TO_POINTER(DROP_LANG));
	gtk_grid_attach(GTK_GRID(grid), settingName(T(S_SET_THEME)), 2, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), gTheme = dropdown(themes, gCfg.theme), 3, 0, 1, 1);
	g_signal_connect(gTheme, "notify::selected", G_CALLBACK(onDropdown), GINT_TO_POINTER(DROP_THEME));
	gtk_grid_attach(GTK_GRID(grid), settingName(T(S_SET_INTERVAL)), 0, 1, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), c = dropdown((const char* const*)minutes, nearest(INTERVALS, G_N_ELEMENTS(INTERVALS), gCfg.interval)), 1, 1, 1, 1);
	g_signal_connect(c, "notify::selected", G_CALLBACK(onDropdown), GINT_TO_POINTER(DROP_INTERVAL));
	gtk_grid_attach(GTK_GRID(grid), settingName(T(S_SET_ICON)), 2, 1, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), gIcon = dropdown(icons, gCfg.icon), 3, 1, 1, 1);
	g_signal_connect(gIcon, "notify::selected", G_CALLBACK(onDropdown), GINT_TO_POINTER(DROP_ICON));
	/* the size is chosen per screen: the screen first (the widget's own, to begin with), then its size */
	gtk_grid_attach(GTK_GRID(grid), settingName(T(S_SET_SCREEN)), 0, 2, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), gScreen = dropdown((const char* const*)screens, MAX(at, 0)), 1, 2, 1, 1);
	g_signal_connect(gScreen, "notify::selected", G_CALLBACK(onDropdown), GINT_TO_POINTER(DROP_SCREEN));
	gtk_grid_attach(GTK_GRID(grid), settingName(T(S_SET_SIZE)), 2, 2, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), gSize = dropdown((const char* const*)sizes, 2), 3, 2, 1, 1);
	g_signal_connect(gSize, "notify::selected", G_CALLBACK(onDropdown), GINT_TO_POINTER(DROP_SIZE));
	gtk_grid_attach(GTK_GRID(grid), settingName(T(S_SET_BACK)), 0, 3, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), c = dropdown((const char* const*)backs, nearest(BACKS, G_N_ELEMENTS(BACKS), gCfg.opacity)), 1, 3, 1, 1);
	g_signal_connect(c, "notify::selected", G_CALLBACK(onDropdown), GINT_TO_POINTER(DROP_BACK));
	gtk_grid_attach(GTK_GRID(grid), settingName(T(S_SET_PALETTE)), 0, 4, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), c = dropdown(palettes, gCfg.palette), 1, 4, 1, 1);
	g_signal_connect(c, "notify::selected", G_CALLBACK(onDropdown), GINT_TO_POINTER(DROP_PALETTE));
	gtk_box_append(GTK_BOX(root), grid);

	for (int k = 0; k < CHECK_COUNT; k++)
	{
		static const int texts[CHECK_COUNT] = { S_SET_AUTOSTART, S_SET_ONTOP, S_SET_SCREENS, S_SET_UPDATES };
		int on = k == CHECK_AUTOSTART ? gCfg.autoStart : k == CHECK_ONTOP ? gCfg.onTop : k == CHECK_SCREENS ? gCfg.everyScreen
		                                                                                                  : gCfg.checkUpdates;
		c = gtk_check_button_new_with_label(T(texts[k]));
		gtk_check_button_set_active(GTK_CHECK_BUTTON(c), on);
		g_signal_connect(c, "toggled", G_CALLBACK(onCheck), GINT_TO_POINTER(k));
		gtk_box_append(GTK_BOX(root), c);
	}
	gtk_box_append(GTK_BOX(root), label(T(S_SET_NOTE), FALSE, TRUE));

	buttons = box(GTK_ORIENTATION_HORIZONTAL, 8);
	c = gtk_button_new_with_label(T(S_MENU_ABOUT));
	g_signal_connect(c, "clicked", G_CALLBACK(onAbout), NULL);
	gtk_box_append(GTK_BOX(buttons), c);
	c = gtk_button_new_with_label(T(S_MENU_RESETPOS));
	g_signal_connect(c, "clicked", G_CALLBACK(onResetPos), NULL);
	gtk_box_append(GTK_BOX(buttons), c);
	c = gtk_button_new_with_label(T(S_SET_PINGS));
	g_signal_connect(c, "clicked", G_CALLBACK(onPings), NULL);
	gtk_box_append(GTK_BOX(buttons), c);
	c = gtk_button_new_with_label(T(S_CLOSE));
	gtk_widget_set_hexpand(c, TRUE);
	gtk_widget_set_halign(c, GTK_ALIGN_END);
	g_signal_connect(c, "clicked", G_CALLBACK(onClose), NULL);
	gtk_box_append(GTK_BOX(buttons), c);
	gtk_box_append(GTK_BOX(root), buttons);

	gtk_window_set_child(gSet, root);
	layoutLimit(gSet);
	fillList(gSrcCount ? 0 : -1);
	for (guint k = 0; k < G_N_ELEMENTS(INTERVALS); k++) g_free(minutes[k]);
	for (guint k = 0; k < G_N_ELEMENTS(SIZES); k++) g_free(sizes[k]);
	for (guint k = 0; k < G_N_ELEMENTS(BACKS); k++) g_free(backs[k]);
	for (guint k = 0; k < nScreens; k++) g_free(screens[k]);
	gFilling = FALSE;
	showScreenSize();
}

void openPings(void)
{
	settingsWindow();
	pingWindow(gSet);
}

void settingsWindow(void)
{
	if (!gSet) buildSettings();
	gtk_window_present(gSet);
}

void settingsRefresh(void)
{
	if (!gSet) return;
	if (gSetLang != gCfg.lang)
	{
		/* rebuilt in the new language */
		gtk_window_destroy(gSet);
		buildSettings();
		gtk_window_present(gSet);
		return;
	}
	gFilling = TRUE;
	gtk_drop_down_set_selected(GTK_DROP_DOWN(gTheme), (guint)gCfg.theme);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(gIcon), (guint)gCfg.icon);
	gFilling = FALSE;
	fillList(selected());
}
