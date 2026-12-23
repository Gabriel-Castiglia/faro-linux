/**
  config.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  The settings (~/.config/faro/faro.ini), the list of computers kept in them, and starting
  with the session (~/.config/autostart/faro.desktop).
**/

#include "faro.h"

#include <glib/gstdio.h>
#include <limits.h>

#define GENERAL "Faro"

Config gCfg;
char* gConfigDir;

const char* const ICON_KEYS[ICON_COUNT] = { "night", "blue", "teal", "amber", "red", "purple" };

int newSourceId(void)
{
	static int next = 1;
	return next++;
}

int clampOpacity(int percent) { return percent ? CLAMP(percent, 20, 100) : 0; }

void copyText(char* out, const char* s, gsize cap)
{
	const char* end;

	g_strlcpy(out, s, cap);
	if (!g_utf8_validate(out, -1, &end)) out[end - out] = 0;
}

static char* configFile(void) { return g_build_filename(gConfigDir, "faro.ini", NULL); }

static int getInt(GKeyFile* k, const char* group, const char* key, int def, int lo, int hi)
{
	GError* e = NULL;
	int v = g_key_file_get_integer(k, group, key, &e);
	if (e) { g_error_free(e); return def; }
	return CLAMP(v, lo, hi);
}

static void getStr(GKeyFile* k, const char* group, const char* key, char* out, size_t cap)
{
	char* v = g_key_file_get_string(k, group, key, NULL);
	copyText(out, v ? v : "", cap);
	g_free(v);
}

/* The language of the session (LANGUAGE, LC_ALL, LC_MESSAGES, LANG), for a first start. */
static int sessionLanguage(void)
{
	const char* const* names = g_get_language_names();
	for (; *names; names++)
	{
		if (g_str_has_prefix(*names, "ja")) return LANG_JP;
		if (g_str_has_prefix(*names, "es")) return LANG_ES;
		if (g_str_has_prefix(*names, "en")) return LANG_EN;
	}
	return LANG_EN;
}

/* The computer Faro runs on, which is what a first start shows. */
static void defaultSources(void)
{
	memset(&gSrc[0], 0, sizeof gSrc[0]);
	gSrc[0].id = newSourceId();
	copyText(gSrc[0].name, g_get_host_name(), sizeof gSrc[0].name);
	gSrc[0].kind = KIND_LOCAL;
	gSrc[0].port = 22;
	gSrcCount = 1;
}

void configLoad(void)
{
	GKeyFile* k = g_key_file_new();
	char* f;
	int n;

	gConfigDir = g_build_filename(g_get_user_config_dir(), "faro", NULL);
	f = configFile();
	g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL);
	g_free(f);

	gCfg.lang = getInt(k, GENERAL, "Language", sessionLanguage(), 0, LANG_COUNT - 1);
	gCfg.interval = getInt(k, GENERAL, "Interval", 5, 1, 60);
	gCfg.autoStart = getInt(k, GENERAL, "AutoStart", 1, 0, 1);
	gCfg.onTop = getInt(k, GENERAL, "OnTop", 0, 0, 1);
	gCfg.everyScreen = getInt(k, GENERAL, "EveryScreen", 0, 0, 1);
	gCfg.checkUpdates = getInt(k, GENERAL, "CheckUpdates", 1, 0, 1);
	gCfg.updatesAsked = getInt(k, GENERAL, "CheckUpdatesAsked", 0, 0, 1);
	gCfg.theme = getInt(k, GENERAL, "Theme", THEME_NIGHT, 0, THEME_COUNT - 1);
	gCfg.opacity = clampOpacity(getInt(k, GENERAL, "Opacity", 0, 0, 100));
	gCfg.palette = getInt(k, GENERAL, "Colours", PALETTE_THEME, 0, PALETTE_COUNT - 1);
	gCfg.icon = getInt(k, GENERAL, "IconColour", ICON_BLUE, 0, ICON_COUNT - 1);
	gCfg.x = getInt(k, GENERAL, "X", INT_MIN, INT_MIN, INT_MAX);
	gCfg.y = getInt(k, GENERAL, "Y", INT_MIN, INT_MIN, INT_MAX);
	gCfg.lastUpdateCheck = g_key_file_get_int64(k, GENERAL, "UpdateCheck", NULL);

	/* the place of the copy on each other screen, keyed by that screen's place on the desktop */
	gCfg.screens = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	{
		char** keys = g_key_file_get_keys(k, "Screens", NULL, NULL);
		for (char** p = keys; p && *p; p++)
			g_hash_table_insert(gCfg.screens, g_strdup(*p), g_key_file_get_string(k, "Screens", *p, NULL));
		g_strfreev(keys);
	}
	/* the size of the widget on each screen, in percent, under the same keys */
	gCfg.sizes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	{
		char** keys = g_key_file_get_keys(k, "Sizes", NULL, NULL);
		for (char** p = keys; p && *p; p++)
			g_hash_table_insert(gCfg.sizes, g_strdup(*p),
			                    GINT_TO_POINTER(getInt(k, "Sizes", *p, 100, SCREEN_SIZE_MIN, SCREEN_SIZE_MAX)));
		g_strfreev(keys);
	}

	n = getInt(k, "Computers", "Count", -1, -1, MAX_SOURCES);
	if (n < 0) defaultSources();
	else
	{
		gSrcCount = 0;
		for (int i = 0; i < n; i++)
		{
			char group[32];
			Source* s = &gSrc[gSrcCount];

			g_snprintf(group, sizeof group, "Computer%d", i + 1);
			memset(s, 0, sizeof *s);
			getStr(k, group, "Name", s->name, sizeof s->name);
			if (!s->name[0]) continue;
			s->id = newSourceId();
			s->kind = getInt(k, group, "Kind", KIND_LOCAL, KIND_LOCAL, KIND_SSH);
			getStr(k, group, "Host", s->host, sizeof s->host);
			getStr(k, group, "User", s->user, sizeof s->user);
			getStr(k, group, "Key", s->key, sizeof s->key);
			s->port = getInt(k, group, "Port", 22, 1, 65535);
			s->os = getInt(k, group, "System", OS_AUTO, OS_AUTO, OS_POSIX);
			if (s->kind == KIND_SSH && !s->host[0]) continue;   /* nothing to reach */
			gSrcCount++;
		}
	}
	gPing.enabled = getInt(k, GENERAL, "Pings", 0, 0, 1);
	gPing.days = getInt(k, GENERAL, "PingDays", WORKDAYS, 0, EVERY_DAY);
	gPing.workFrom = getInt(k, GENERAL, "WorkFrom", 9 * 60, 0, DAY_MIN - 15);
	gPing.workTo = getInt(k, GENERAL, "WorkTo", 18 * 60, gPing.workFrom + 15, DAY_MIN);
	{
		char* times = g_key_file_get_string(k, GENERAL, "PingTimes", NULL);
		pingParseTimes(&gPing, times);
		g_free(times);
	}
	g_key_file_free(k);
}

/* What tells one computer from another in last.ini: how it is reached, not its name. */
static char* lastKey(const Source* s)
{
	char *t, *k;

	if (s->kind != KIND_SSH) return g_strdup("local");
	t = g_strdup_printf("%s@%s:%d", s->user, s->host, s->port);
	k = g_compute_checksum_for_string(G_CHECKSUM_SHA256, t, -1);
	g_free(t);
	k[16] = 0;
	return k;
}

void lastSave(void)
{
	GKeyFile* k = g_key_file_new();
	char* f = g_build_filename(gConfigDir, "last.ini", NULL);

	for (int i = 0; i < gSrcCount; i++)
	{
		char *line = usageLine(&gUse[i]), *key = lastKey(&gSrc[i]);
		if (line) g_key_file_set_string(k, "Last", key, line);
		g_free(line); g_free(key);
	}
	g_mkdir_with_parents(gConfigDir, 0700);
	g_key_file_save_to_file(k, f, NULL);
	g_free(f);
	g_key_file_free(k);
}

void lastLoad(void)
{
	GKeyFile* k = g_key_file_new();
	char* f = g_build_filename(gConfigDir, "last.ini", NULL);

	g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL);
	for (int i = 0; i < gSrcCount; i++)
	{
		char *key = lastKey(&gSrc[i]), *line = g_key_file_get_string(k, "Last", key, NULL);
		ProbeResult r;
		memset(&r, 0, sizeof r);
		if (line && parseProbeLine(line, &r) && r.ok) usageTake(&gUse[i], &r, g_get_real_time() / G_USEC_PER_SEC);
		g_free(line); g_free(key);
	}
	g_free(f);
	g_key_file_free(k);
}

/* Everything, rewritten in one go. A demo run saves nothing. */
void configSave(void)
{
	GKeyFile* k;
	char* f;

	if (gDemo) return;
	k = g_key_file_new();
	g_key_file_set_integer(k, GENERAL, "Language", gCfg.lang);
	g_key_file_set_integer(k, GENERAL, "Interval", gCfg.interval);
	g_key_file_set_integer(k, GENERAL, "AutoStart", gCfg.autoStart);
	g_key_file_set_integer(k, GENERAL, "OnTop", gCfg.onTop);
	g_key_file_set_integer(k, GENERAL, "EveryScreen", gCfg.everyScreen);
	g_key_file_set_integer(k, GENERAL, "CheckUpdates", gCfg.checkUpdates);
	g_key_file_set_integer(k, GENERAL, "CheckUpdatesAsked", gCfg.updatesAsked);
	g_key_file_set_integer(k, GENERAL, "Theme", gCfg.theme);
	g_key_file_set_integer(k, GENERAL, "Opacity", gCfg.opacity);
	g_key_file_set_integer(k, GENERAL, "Colours", gCfg.palette);
	g_key_file_set_integer(k, GENERAL, "IconColour", gCfg.icon);
	if (gCfg.x != INT_MIN) { g_key_file_set_integer(k, GENERAL, "X", gCfg.x); g_key_file_set_integer(k, GENERAL, "Y", gCfg.y); }
	g_key_file_set_int64(k, GENERAL, "UpdateCheck", gCfg.lastUpdateCheck);
	g_key_file_set_integer(k, GENERAL, "Pings", gPing.enabled);
	g_key_file_set_integer(k, GENERAL, "PingDays", gPing.days);
	g_key_file_set_integer(k, GENERAL, "WorkFrom", gPing.workFrom);
	g_key_file_set_integer(k, GENERAL, "WorkTo", gPing.workTo);
	{
		char* times = pingTimesText(&gPing);
		g_key_file_set_string(k, GENERAL, "PingTimes", times);
		g_free(times);
	}
	{
		GHashTableIter it;
		gpointer key, value;
		g_hash_table_iter_init(&it, gCfg.screens);
		while (g_hash_table_iter_next(&it, &key, &value)) g_key_file_set_string(k, "Screens", key, value);
		g_hash_table_iter_init(&it, gCfg.sizes);
		while (g_hash_table_iter_next(&it, &key, &value)) g_key_file_set_integer(k, "Sizes", key, GPOINTER_TO_INT(value));
	}
	g_key_file_set_integer(k, "Computers", "Count", gSrcCount);
	for (int i = 0; i < gSrcCount; i++)
	{
		char group[32];
		const Source* s = &gSrc[i];

		g_snprintf(group, sizeof group, "Computer%d", i + 1);
		g_key_file_set_string(k, group, "Name", s->name);
		g_key_file_set_integer(k, group, "Kind", s->kind);
		g_key_file_set_string(k, group, "Host", s->host);
		g_key_file_set_string(k, group, "User", s->user);
		g_key_file_set_string(k, group, "Key", s->key);
		g_key_file_set_integer(k, group, "Port", s->port);
		g_key_file_set_integer(k, group, "System", s->os);
	}
	g_mkdir_with_parents(gConfigDir, 0700);
	f = configFile();
	g_key_file_save_to_file(k, f, NULL);
	g_free(f);
	g_key_file_free(k);
}

/* Starting with the session is an XDG autostart entry that runs the installed program. */
void setAutoStart(gboolean on)
{
	char* dir = g_build_filename(g_get_user_config_dir(), "autostart", NULL);
	char* f = g_build_filename(dir, "faro.desktop", NULL);

	if (gDemo) { g_free(f); g_free(dir); return; }
	if (on)
	{
		static const char entry[] =
			"[Desktop Entry]\nType=Application\nName=Faro\nExec=faro\nIcon=" APP_ID "\n"
			"X-GNOME-Autostart-enabled=true\nNoDisplay=true\n";
		g_mkdir_with_parents(dir, 0700);
		g_file_set_contents(f, entry, -1, NULL);
	}
	else g_unlink(f);
	g_free(f);
	g_free(dir);
}
