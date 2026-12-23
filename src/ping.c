/**
  ping.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  Session pings: a one-word message to Claude at set times, so that the 5-hour windows of the
  plan start when the user wants them to and reset inside working hours. The plan (days, times,
  working hours) is kept in faro.ini; a block of the user's crontab runs "faro --ping" at those
  times. A ping first measures this computer and sends nothing when a window is already open,
  so two computers on the same account never spend a message twice. When the window it finds
  open ends where the plan would lose a fresh limit, it leaves one more ping for the minute
  after that window ends: a line of the block for that day and time, which the next ping takes
  out again.
**/

#include "faro.h"

#include <stdlib.h>
#include <time.h>

#define BLOCK_BEGIN  "# BEGIN Faro session pings (written by Faro: change them in its Settings)"
#define BLOCK_END    "# END Faro session pings"
#define ONCE_MARK    " # once"          /* the end of the block's line of the one extra ping */
#define PING_LATE    10                 /* minutes a ping may follow the reset it is meant for */
#define PING_SECONDS "180"              /* a cold start of Claude Code takes a while */
#define RETRY_MAX    3                  /* measurements repeated while there is no network... */
#define RETRY_WAIT   25                 /* ...this many seconds after each... */
#define RETRY_UNTIL  180                /* ...and none after this */
#define LOG_KEEP     (32 * 1024)        /* the log is cut back to its newest part past twice this */
#define LOG_STAMP    17                 /* a line's "2026-12-14 10:01 ", before the result */

PingPlan gPing;

/* ------------------------------------------------------------------ the plan */

static int cmpInt(const void* a, const void* b) { return *(const int*)a - *(const int*)b; }

/* Sorted, without repeats, each a minute of the day. */
void pingTidy(PingPlan* p)
{
	int n = 0;

	for (int i = 0; i < p->n; i++) p->at[i] = ((p->at[i] % DAY_MIN) + DAY_MIN) % DAY_MIN;
	qsort(p->at, (size_t)p->n, sizeof(int), cmpInt);
	for (int i = 0; i < p->n; i++)
		if (!n || p->at[i] != p->at[n - 1]) p->at[n++] = p->at[i];
	p->n = n;
}

/* Minutes of [a, b) that fall inside the working hours of any day. */
static int workOverlap(const PingPlan* p, int a, int b)
{
	int sum = 0;

	for (int day = -1; day <= 1; day++)
	{
		int lo = p->workFrom + day * DAY_MIN, hi = p->workTo + day * DAY_MIN;
		int s = MAX(a, lo), e = MIN(b, hi);
		if (e > s) sum += e - s;
	}
	return sum;
}

/* A day like any other, minute by minute: a ping, or the user's own first message at any time
 * of the working hours, opens a window when none is open; Claude counts a window from the minute
 * of the message that opens it. The day before is followed first, since one of its windows
 * may still be open after midnight; a ping a few minutes after the user's message counts as
 * the one that opens the window. Returns the number of today's windows; win[k].ping is the
 * ping that opens it, -1 for the user's own message, and opens[i] (when given) the window ping
 * i opens, or -1 when it finds one already open. withPings 0 shows the day without them. */
int pingWindows(const PingPlan* p, int withPings, PingWindow* win, int cap, int* opens)
{
	int n = 0, openUntil = INT_MIN;

	if (opens) for (int i = 0; i < p->n; i++) opens[i] = -1;
	for (int t = -DAY_MIN; t < DAY_MIN; t++)
	{
		int m = t < 0 ? t + DAY_MIN : t, ping = -1, start;
		if (withPings)
			for (int i = 0; i < p->n; i++) if (p->at[i] == m) ping = i;
		if (ping < 0 && !(m >= p->workFrom && m < p->workTo)) continue;
		if (t < openUntil) continue;
		start = t;
		openUntil = start + WINDOW_MIN;
		/* a ping a few minutes later opens nearly the same window: it is the ping's, which still
		 * opens it on a day the user sends nothing at that time */
		if (ping < 0 && withPings)
			for (int i = 0; i < p->n; i++)
				if (p->at[i] > m && p->at[i] <= m + PING_LATE) { ping = i; break; }
		if (t < 0 || n >= cap) continue;
		win[n].start = start;
		win[n].end = start + WINDOW_MIN;
		win[n].ping = ping;
		win[n].work = workOverlap(p, win[n].start, win[n].end);
		if (ping >= 0 && opens) opens[ping] = n;
		n++;
	}
	return n;
}

/* How many fresh limits the working hours see in a day, with the pings or without them. */
int pingFreshLimits(const PingPlan* p, int withPings)
{
	PingWindow w[MAX_WINDOWS];
	int n = pingWindows(p, withPings, w, MAX_WINDOWS, NULL), count = 0;

	for (int k = 0; k < n; k++) if (w[k].work > 0) count++;
	return count;
}

int pingNext(const PingPlan* p, int weekday, int minute, int* inDays)
{
	if (!p->enabled || !p->n || !p->days) return -1;
	for (int ahead = 0; ahead <= 7; ahead++)
	{
		if (!(p->days & (1 << ((weekday + ahead) % 7)))) continue;
		for (int i = 0; i < p->n; i++)
			if (ahead || p->at[i] > minute) { *inDays = ahead; return p->at[i]; }
	}
	return -1;
}

/* Minutes of [t0, t1), counted from `minute` of `weekday`, that fall in the working hours of a
 * day of the plan. */
static int planWork(const PingPlan* p, int weekday, int minute, int t0, int t1)
{
	int sum = 0;

	for (int t = t0; t < t1; t++)
	{
		int at = minute + t, m = at % DAY_MIN, d = (weekday + at / DAY_MIN) % 7;
		if ((p->days & (1 << d)) && m >= p->workFrom && m < p->workTo) sum++;
	}
	return sum;
}

/* The windows that open in the day that follows `minute` of `weekday`, with no window open at
 * its start, as pingWindows counts them: a ping of the plan opens one, and so does the user's
 * own first message at any minute of the working hours (here only on the days of the plan);
 * extra adds a ping at the first minute. Returns how many of them reach the working hours. */
static int freshAhead(const PingPlan* p, int weekday, int minute, int extra)
{
	int openUntil = 0, count = 0;

	for (int t = 0; t < DAY_MIN; t++)
	{
		int at = minute + t, m = at % DAY_MIN, d = (weekday + at / DAY_MIN) % 7, opens = 0;
		if (t < openUntil) continue;
		if (p->days & (1 << d))
		{
			for (int i = 0; i < p->n; i++) if (p->at[i] == m) opens = 1;
			if (m >= p->workFrom && m < p->workTo) opens = 1;
		}
		if (t == 0 && extra) opens = 1;
		if (!opens) continue;
		openUntil = t + WINDOW_MIN;
		if (planWork(p, weekday, minute, t, openUntil) > 0) count++;
	}
	return count;
}

int pingRetryHelps(const PingPlan* p, int weekday, int minute)
{
	if (!p->enabled || !p->n || !p->days) return 0;
	return freshAhead(p, weekday, minute, 1) > freshAhead(p, weekday, minute, 0);
}

char* pingBadge(void)
{
	GDateTime* now = g_date_time_new_now_local();
	int weekday = g_date_time_get_day_of_week(now) - 1, days = 0;
	int m = pingNext(&gPing, weekday, g_date_time_get_hour(now) * 60 + g_date_time_get_minute(now), &days);
	char when[48];

	g_date_time_unref(now);
	if (m < 0) return g_strdup(T(S_PING_BADGE_OFF));
	if (days) g_snprintf(when, sizeof when, "%s %02d:%02d", T(S_DAY_MON + (weekday + days) % 7), m / 60, m % 60);
	else g_snprintf(when, sizeof when, "%02d:%02d", m / 60, m % 60);
	return TR(S_PING_BADGE, when);
}

/* The pings that make the most of the working hours: the first window ends one hour into
 * them, and each next ping follows the reset by a minute or more (the clocks of the computer
 * and of Claude need not agree to the second). */
void pingSuggest(PingPlan* p)
{
	int t = p->workFrom - p->workFrom % 60 + 60 - WINDOW_MIN, k = 0;

	p->n = 0;
	while (p->n < MAX_PINGS && (p->n == 0 || t < p->workTo))
	{
		p->at[p->n++] = t + (k ? 2 * k - 1 : 0);
		t += WINDOW_MIN;
		k++;
	}
	pingTidy(p);
}

/* The times as "05:00 10:01 15:03"; g_free the result. */
char* pingTimesText(const PingPlan* p)
{
	GString* s = g_string_new(NULL);

	for (int i = 0; i < p->n; i++) g_string_append_printf(s, i ? " %02d:%02d" : "%02d:%02d", p->at[i] / 60, p->at[i] % 60);
	return g_string_free(s, FALSE);
}

void pingParseTimes(PingPlan* p, const char* text)
{
	char** parts = g_strsplit_set(text ? text : "", " ,", -1);

	p->n = 0;
	for (char** s = parts; *s && p->n < MAX_PINGS; s++)
	{
		int h, m;
		if (sscanf(*s, "%d:%d", &h, &m) == 2 && h >= 0 && h < 24 && m >= 0 && m < 60) p->at[p->n++] = h * 60 + m;
	}
	g_strfreev(parts);
	pingTidy(p);
}

/* ------------------------------------------------------------------ the crontab */

/* The user's crontab without Faro's block, byte by byte as it is, into *rest (g_free it). Returns
 * 0, or the status of a crontab that could not be read: *rest is NULL then, and nothing may be
 * written over what is there. */
static int crontabWithoutBlock(char** rest, gboolean* had, char** once)
{
	const char* list[] = { "crontab", "-l", NULL };
	char *out = NULL, **lines;
	int code = runCommand(list, NULL, NULL, &out, NULL);
	GString* keep;
	gboolean inside = FALSE;

	*rest = NULL;
	*had = FALSE;
	if (once) *once = NULL;
	if (code != 0)
	{
		/* a user who never had one: the only failure that means an empty crontab */
		gboolean none = code > 0 && out && strstr(out, "no crontab for");
		g_free(out);
		if (!none) return code;
		*rest = g_strdup("");
		return 0;
	}
	keep = g_string_new(NULL);
	lines = g_strsplit(out, "\n", -1);
	for (char** l = lines; *l; l++)
	{
		if (!strcmp(*l, BLOCK_BEGIN)) { inside = *had = TRUE; continue; }
		if (inside)
		{
			if (!strcmp(*l, BLOCK_END)) inside = FALSE;
			else if (once && !*once && g_str_has_suffix(*l, ONCE_MARK)) *once = g_strdup(*l);
			continue;
		}
		if (**l || l[1]) { g_string_append(keep, *l); g_string_append_c(keep, '\n'); }
	}
	g_strfreev(lines);
	g_free(out);
	/* a block without its end: there is no telling which of the lines below it are the user's */
	if (inside) { g_string_free(keep, TRUE); if (once) { g_free(*once); *once = NULL; } return 1; }
	*rest = g_string_free(keep, FALSE);
	return 0;
}

/* This program as a word of a crontab command: quoted for the shell, and with the % that cron
 * would take for the end of the command escaped. */
static char* programWord(void)
{
	char* exe = g_file_read_link("/proc/self/exe", NULL);
	char *quoted, *word, **parts;

	/* replaced by an update while it runs */
	if (exe && g_str_has_suffix(exe, " (deleted)")) exe[strlen(exe) - strlen(" (deleted)")] = 0;
	quoted = g_shell_quote(exe ? exe : "/usr/bin/faro");
	parts = g_strsplit(quoted, "%", -1);
	word = g_strjoinv("\\%", parts);
	g_strfreev(parts);
	g_free(quoted);
	g_free(exe);
	return word;
}

/* The block: one line per time, the days in cron's numbers (0 is Sunday), and the line of the
 * extra ping when there is one. It outlives the program when the package is removed, so each
 * line first looks whether the program is there. */
static void appendBlock(GString* s, const char* once)
{
	char* faro = programWord();
	GString* days = g_string_new(NULL);

	for (int d = 0; d < 7; d++)
		if (gPing.days & (1 << d)) g_string_append_printf(days, days->len ? ",%d" : "%d", (d + 1) % 7);
	g_string_append_printf(s, "%s\n", BLOCK_BEGIN);
	for (int i = 0; i < gPing.n; i++)
		g_string_append_printf(s, "%d %d * * %s [ -x %s ] && %s --ping >/dev/null 2>&1\n", gPing.at[i] % 60, gPing.at[i] / 60,
		                       days->str, faro, faro);
	if (once) g_string_append_printf(s, "%s\n", once);
	g_string_append_printf(s, "%s\n", BLOCK_END);
	g_string_free(days, TRUE);
	g_free(faro);
}

/* The block written again from the plan, or taken out when nothing is to be sent. The line of
 * the extra ping is kept with keepOnce, or replaced by once when that is given. Returns 0 when
 * crontab accepted it. */
static int writeBlock(gboolean keepOnce, const char* once)
{
	const char* write[] = { "crontab", "-", NULL };
	gboolean had, wanted = gPing.enabled && gPing.n && gPing.days;
	char *rest, *said = NULL, *old = NULL;
	GString* s;
	int code;

	if (gDemo) return 0;
	code = crontabWithoutBlock(&rest, &had, &old);
	if (code < 0 && !wanted) return 0;  /* no crontab program: there is no block to take out */
	if (code != 0) return code;
	s = g_string_new(rest);
	g_free(rest);
	if (wanted) appendBlock(s, once ? once : keepOnce ? old : NULL);
	else if (!had) { g_string_free(s, TRUE); g_free(old); return 0; }
	code = runCommand(write, NULL, s->str, &said, NULL);
	g_free(said);
	g_free(old);
	g_string_free(s, TRUE);
	return code;
}

int pingApply(void) { return writeBlock(TRUE, NULL); }

void pingDropRetry(void)
{
	gboolean had;
	char *rest = NULL, *once = NULL;

	if (gDemo) return;
	if (crontabWithoutBlock(&rest, &had, &once) == 0 && once) writeBlock(FALSE, NULL);
	g_free(rest);
	g_free(once);
}

/* The line of the extra ping at `at`: cron runs it on that day of that month, and the next ping
 * takes it out, before it comes round again a year later. */
static int addRetry(GDateTime* at)
{
	char* faro = programWord();
	char* line = g_strdup_printf("%d %d %d %d * [ -x %s ] && %s --ping >/dev/null 2>&1" ONCE_MARK,
	                             g_date_time_get_minute(at), g_date_time_get_hour(at), g_date_time_get_day_of_month(at),
	                             g_date_time_get_month(at), faro, faro);
	int code = writeBlock(FALSE, line);
	g_free(line);
	g_free(faro);
	return code;
}

gboolean pingTaskExists(void)
{
	gboolean had;
	char* rest;

	if (gDemo) return gPing.enabled;    /* the pictures of the guide show a plan in place */
	crontabWithoutBlock(&rest, &had, NULL);
	g_free(rest);
	return had;
}

/* ------------------------------------------------------------------ the log */

static char* logPath(void) { return g_build_filename(gConfigDir, "pings.log", NULL); }

/* One line per ping: "2026-12-14 10:01 sent", "... open 15:00" (a window was already open
 * until then), "... open 08:10 retry 08:11" (and one more ping was left for 08:11) or
 * "... failed <reason>". */
static void logLine(const char* what)
{
	char* path = logPath();
	GDateTime* now = g_date_time_new_now_local();
	char* when = g_date_time_format(now, "%Y-%m-%d %H:%M");
	char* old = NULL;
	gsize len = 0;
	GString* s;

	g_mkdir_with_parents(gConfigDir, 0700);
	g_file_get_contents(path, &old, &len, NULL);
	s = g_string_new(NULL);
	if (old && len > 2 * LOG_KEEP)
	{
		/* keep the newest part, from the start of a line */
		const char* from = strchr(old + len - LOG_KEEP, '\n');
		g_string_append(s, from ? from + 1 : "");
	}
	else if (old) g_string_append(s, old);
	g_string_append_printf(s, "%s %s\n", when, what);
	g_file_set_contents(path, s->str, (gssize)s->len, NULL);
	g_string_free(s, TRUE);
	g_free(old);
	g_free(when);
	g_date_time_unref(now);
	g_free(path);
}

/* The last line of the log, as the Settings show it; FALSE when no ping has run yet. retry gets
 * the time of the extra ping an open window left, or stays empty. */
gboolean pingLastLine(char* when, int whenCap, int* what, char* detail, int detailCap, char* retry, int retryCap)
{
	char *path = logPath(), *text = NULL, *line = NULL, *p;
	gboolean found = FALSE;

	if (g_file_get_contents(path, &text, NULL, NULL))
	{
		for (p = text; *p; p++)
			if ((p == text || p[-1] == '\n') && strlen(p) > LOG_STAMP) line = p;
		if (line)
		{
			if ((p = strchr(line, '\n')) != NULL) *p = 0;
			g_strlcpy(when, line, MIN(whenCap, LOG_STAMP));
			p = line + LOG_STAMP;
			*what = g_str_has_prefix(p, "sent") ? PING_SENT : g_str_has_prefix(p, "open") ? PING_OPEN : PING_FAILED;
			p = strchr(p, ' ');
			copyText(retry, "", retryCap);
			if (p && *what == PING_OPEN)
			{
				char* r = strstr(p + 1, " retry ");
				if (r) { copyText(retry, r + 7, retryCap); *r = 0; }
			}
			copyText(detail, p ? p + 1 : "", detailCap);
			found = TRUE;
		}
	}
	g_free(text);
	g_free(path);
	return found;
}

/* ------------------------------------------------------------------ faro --ping */

/* Claude Code of this user: the native install first, then whatever the PATH finds (cron's
 * PATH is short, so the usual places are looked at by name). */
static char* findClaude(void)
{
	const char* home = g_get_home_dir();
	char* places[3] = { g_build_filename(home, ".local", "bin", "claude", NULL),
	                    g_build_filename(home, ".claude", "local", "claude", NULL), NULL };
	char* found = NULL;

	for (int k = 0; k < 2; k++)
	{
		if (!found && g_file_test(places[k], G_FILE_TEST_IS_EXECUTABLE)) found = g_strdup(places[k]);
		g_free(places[k]);
	}
	return found ? found : g_find_program_in_path("claude");
}

/* This computer measured for a ping. Just woken up, it may have no network yet: the measurement is
 * repeated for a while, also when the sign-in could not be renewed, which is how the lack of a
 * network shows when the access token has run out meanwhile. */
static void measureForPing(ProbeResult* r)
{
	Source me = { 0 };
	gint64 start = now();

	me.kind = KIND_LOCAL;
	for (int tries = 0;; tries++)
	{
		memset(r, 0, sizeof *r);
		probeMeasure(&me, r);
		if (r->ok || (r->errCode != ERR_NET && r->errCode != ERR_EXPIRED)) return;
		if (tries == RETRY_MAX || now() - start > RETRY_UNTIL) return;
		g_usleep(RETRY_WAIT * G_USEC_PER_SEC);
	}
}

/* The first sentence of what Claude Code said when it failed: what follows is the whole answer of
 * the server. */
static void firstSentence(char* s)
{
	char* end;

	g_strstrip(s);
	if ((end = strpbrk(s, "\r\n{")) != NULL) *end = 0;
	if ((end = strstr(s, ". ")) != NULL) end[1] = 0;
	g_strchomp(s);
}

/* Run by cron: measures this computer, and sends the message only when no window is open. */
int runPing(void)
{
	ProbeResult r;
	char* claude;
	char *out = NULL, what[300];
	int code;

	pingDropRetry();                    /* this is it, or a ping of the plan came first */
	measureForPing(&r);
	if (r.ok && r.hasS5h && r.s5hReset > now() + 60)
	{
		/* the reset is reported a fraction before the minute; the extra ping goes at the start
		 * of the minute after it */
		GDateTime* until = g_date_time_new_from_unix_local(r.s5hReset + 1);
		GDateTime* again = g_date_time_new_from_unix_local(r.s5hReset + 1 - g_date_time_get_second(until) + 60);
		char* hm = g_date_time_format(until, "%H:%M");
		g_snprintf(what, sizeof what, "open %s", hm);
		if (again && pingRetryHelps(&gPing, g_date_time_get_day_of_week(again) - 1,
		                            g_date_time_get_hour(again) * 60 + g_date_time_get_minute(again)) &&
		    addRetry(again) == 0)
		{
			char* rhm = g_date_time_format(again, "%H:%M");
			g_snprintf(what, sizeof what, "open %s retry %s", hm, rhm);
			g_free(rhm);
		}
		logLine(what);
		g_free(hm);
		if (again) g_date_time_unref(again);
		g_date_time_unref(until);
		return 0;
	}
	if (!(claude = findClaude())) { logLine("failed NOCLAUDE"); return 1; }
	{
		/* as the probes run it: without the user's settings or hooks, and keeping no session */
		const char* argv[] = { "timeout", PING_SECONDS, claude, "-p", "hi", "--model", "haiku",
		                       "--setting-sources=", "--no-session-persistence", NULL };
		code = runCommand(argv, g_get_home_dir(), NULL, &out, NULL);
	}
	if (code == 0) logLine("sent");
	else
	{
		char* said = g_utf8_make_valid(out ? out : "", -1);
		firstSentence(said);
		g_snprintf(what, sizeof what, "failed %s", code == 124 ? "TIMEOUT" : code < 0 ? "START" : *said ? said : "EXIT");
		logLine(what);
		g_free(said);
	}
	g_free(out);
	g_free(claude);
	return code != 0;
}
