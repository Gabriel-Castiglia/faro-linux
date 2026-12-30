/**
  probe.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  Measuring one computer. The measuring itself is done by a small script on that computer
  (probe_posix.py for Linux and macOS, probe_windows.ps1 for Windows, both built into the
  program by tools/embed_probes.py), so the sign-in token never leaves it: Faro starts python3
  here, or ssh for another computer, hands it the script (on its standard input, or for a Windows
  computer on the command line) and reads back one line of JSON. Each measurement runs on a
  thread of its own (GTask) and hands its answer to the main loop.
**/

#include "faro.h"
#include "probes.h"

#include <stdlib.h>

#define PROBE_SECONDS  "150"            /* a token renewal on a slow computer takes a while */
#define DETECT_SECONDS "30"
#define PS_LINE_MAX    8000             /* under the 8191 characters cmd.exe takes */

/* "iex ([Console]::In.ReadToEnd())" in UTF-16 and base64: PowerShell runs whatever arrives on
 * its standard input as one script. Encoded, it reads the same to cmd.exe and to PowerShell,
 * whichever of the two the SSH server of a Windows computer starts. */
#define PS_RUN    "powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand "
#define PS_REMOTE PS_RUN "aQBlAHgAIAAoAFsAQwBvAG4AcwBvAGwAZQBdADoAOgBJAG4ALgBSAGUAYQBkAFQAbwBFAG4AZAAoACkAKQA="

/* ------------------------------------------------------------------ the answer */

static gboolean isWs(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/* What follows "key": in a JSON object, or NULL. Good enough for the flat object the probes print. */
static const char* jsonAt(const char* text, const char* key)
{
	char pat[40];
	const char* p = text;

	g_snprintf(pat, sizeof pat, "\"%s\"", key);
	while ((p = strstr(p, pat)) != NULL)
	{
		p += strlen(pat);
		while (isWs(*p)) p++;
		if (*p != ':') continue;
		p++;
		while (isWs(*p)) p++;
		return p;
	}
	return NULL;
}

/* A JSON string value into out (escapes kept simple: \" \\ \/ and \uXXXX as '?'). */
static gboolean jsonStr(const char* text, const char* key, char* out, size_t cap)
{
	const char* p = jsonAt(text, key);
	size_t n = 0;

	out[0] = 0;
	if (!p || *p != '"') return FALSE;
	for (p++; *p && *p != '"'; p++)
	{
		char c = *p;
		if (c == '\\' && p[1])
		{
			c = *++p;
			if (c == 'u') { for (int k = 0; k < 4 && p[1]; k++) p++; c = '?'; }
			else if (c == 'n' || c == 't' || c == 'r') c = ' ';
		}
		if (n + 1 < cap) out[n++] = c;
	}
	out[n] = 0;
	return TRUE;
}

static gboolean jsonNum(const char* text, const char* key, double* v)
{
	const char* p = jsonAt(text, key);
	char* end;

	if (!p || *p == 'n') return FALSE;  /* missing or null */
	*v = g_ascii_strtod(p, &end);
	return end != p;
}

static int errorCode(const char* e)
{
	if (g_str_has_prefix(e, "NOLOGIN")) return ERR_NOLOGIN;
	if (g_str_has_prefix(e, "NOCLAUDE")) return ERR_NOCLAUDE;
	if (g_str_has_prefix(e, "EXPIRED")) return ERR_EXPIRED;
	if (g_str_has_prefix(e, "NET")) return ERR_NET;
	if (g_str_has_prefix(e, "REPLY")) return ERR_REPLY;
	return ERR_OTHER;
}

gint64 parseIsoTime(const char* s)
{
	GDateTime* d;
	GTimeZone* utc;
	gint64 t;

	if (!s || !*s) return 0;
	utc = g_time_zone_new_utc();
	d = g_date_time_new_from_iso8601(s, utc);
	g_time_zone_unref(utc);
	if (!d) return 0;
	t = g_date_time_to_unix(d);
	g_date_time_unref(d);
	return t;
}

/* "max" + "default_claude_max_5x" -> "Max 5x"; the multiplier is the last part of the tier. */
void planLabel(const char* plan, const char* tier, char* out, int cap)
{
	char p[32] = "";
	const char* m = tier ? strrchr(tier, '_') : NULL;

	if (plan && plan[0])
	{
		g_strlcpy(p, plan, sizeof p);
		p[0] = g_ascii_toupper(p[0]);
	}
	if (m && g_ascii_isdigit(m[1]) && strchr(m, 'x')) g_snprintf(out, cap, p[0] ? "%s %s" : "%s%s", p, m + 1);
	else g_strlcpy(out, p, cap);
}

int parseProbeLine(const char* text, ProbeResult* r)
{
	char s[256], plan[32], tier[64];
	const char *ok = jsonAt(text, "ok"), *off = jsonAt(text, "off"), *noSsh = jsonAt(text, "no_ssh");
	double v;

	if (!ok) return 0;
	r->ok = g_str_has_prefix(ok, "true");
	r->off = off && g_str_has_prefix(off, "true");
	r->noSsh = noSsh && g_str_has_prefix(noSsh, "true");
	if (jsonNum(text, "measured", &v) && v > 0) r->measuredAt = (gint64)v;
	if (jsonNum(text, "s5h", &v)) { r->hasS5h = 1; r->s5h = v; }
	if (jsonNum(text, "week", &v)) { r->hasWeek = 1; r->week = v; }
	if (jsonStr(text, "s5h_reset", s, sizeof s)) r->s5hReset = parseIsoTime(s);
	if (jsonStr(text, "week_reset", s, sizeof s)) r->weekReset = parseIsoTime(s);
	if (jsonNum(text, "login_ends", &v)) r->loginEnds = (gint64)v;
	for (r->nModels = 0; r->nModels < MAX_MODELS; r->nModels++)
	{
		ModelLimit* m = &r->model[r->nModels];
		char key[16];
		g_snprintf(key, sizeof key, "m%d_name", r->nModels + 1);
		if (!jsonStr(text, key, m->name, sizeof m->name) || !m->name[0]) break;
		key[2] = 0;                     /* "m1" */
		if (!jsonNum(text, key, &m->pct)) m->pct = 0;
		g_snprintf(key, sizeof key, "m%d_reset", r->nModels + 1);
		if (jsonStr(text, key, s, sizeof s)) m->reset = parseIsoTime(s);
	}
	jsonStr(text, "plan", plan, sizeof plan);
	jsonStr(text, "tier", tier, sizeof tier);
	planLabel(plan, tier, r->plan, sizeof r->plan);
	if (!r->ok)
	{
		jsonStr(text, "error", s, sizeof s);
		r->errCode = errorCode(s);
		g_strlcpy(r->errText, s, sizeof r->errText);
	}
	return 1;
}

/* "uname -s || ver" answered "Linux", "Darwin"... or "Microsoft Windows [Version ...]"; asked
 * for its OS variable, a PowerShell answered "Windows_NT". */
int detectOs(const char* out)
{
	const char* p = out;

	if (strstr(out, "Microsoft Windows") || strstr(out, "Windows_NT")) return OS_WINDOWS;
	while (*p)
	{
		while (isWs(*p)) p++;
		if (g_ascii_isalpha(*p)) return OS_POSIX;
		while (*p && *p != '\n') p++;
	}
	return OS_AUTO;
}

/* Host and user names go on a command line: letters, digits and . - _ : @ % [ ] only, and
 * never a leading hyphen, so neither can be taken for an option of ssh. */
gboolean sshNameValid(const char* s, gboolean allowEmpty)
{
	if (!*s) return allowEmpty;
	if (*s == '-') return FALSE;
	for (; *s; s++)
		if (!(g_ascii_isalnum(*s) || strchr(".-_:@%[]", *s))) return FALSE;
	return TRUE;
}

/* ------------------------------------------------------------------ running */

/* The Windows probe as one PowerShell command line, without its comment or blank lines, in UTF-16
 * and base64, so that it does not travel on standard input: the OpenSSH server of Windows does not
 * always pass on the end of that input, and PowerShell would wait for it until the measurement ran
 * out of time. NULL when it would not fit in PS_LINE_MAX characters; the probe then goes on
 * standard input. Free with g_free. */
char* psCommandLine(const char* script)
{
	char** lines = g_strsplit(script, "\n", -1);
	GString* kept = g_string_new(NULL);
	gunichar2* text;
	glong units = 0;
	char* line = NULL;

	for (char** l = lines; *l; l++)
	{
		const char* a = *l;
		gsize n = strlen(*l);
		while (n && (*l)[n - 1] == '\r') n--;
		while (a < *l + n && (*a == ' ' || *a == '\t')) a++;
		if (a == *l + n || *a == '#') continue;
		if (kept->len) g_string_append_c(kept, '\n');
		g_string_append_len(kept, *l, (gssize)n);
	}
	g_strfreev(lines);
	text = kept->len ? g_utf8_to_utf16(kept->str, (glong)kept->len, NULL, &units, NULL) : NULL;
	g_string_free(kept, TRUE);
	if (text && strlen(PS_RUN) + ((gsize)units * 2 + 2) / 3 * 4 <= PS_LINE_MAX)
	{
		guint8* le = g_malloc((gsize)units * 2);
		char* b64;
		for (glong i = 0; i < units; i++)
		{
			le[2 * i] = (guint8)(text[i] & 0xff);
			le[2 * i + 1] = (guint8)(text[i] >> 8);
		}
		b64 = g_base64_encode(le, (gsize)units * 2);
		line = g_strconcat(PS_RUN, b64, NULL);
		g_free(b64);
		g_free(le);
	}
	g_free(text);
	return line;
}

/* The command that reaches s and runs `remote` there (noInput: with nothing on its standard
 * input), or python3 here; NULL when the settings cannot make a safe one. "timeout" (coreutils)
 * stops it when it runs out of time. */
static GPtrArray* command(const Source* s, const char* remote, gboolean noInput, const char* seconds)
{
	GPtrArray* a = g_ptr_array_new_with_free_func(g_free);
	char port[16];

	g_ptr_array_add(a, g_strdup("timeout"));
	g_ptr_array_add(a, g_strdup(seconds));
	if (s->kind == KIND_LOCAL)
	{
		g_ptr_array_add(a, g_strdup("python3"));
		g_ptr_array_add(a, g_strdup("-"));
		g_ptr_array_add(a, NULL);
		return a;
	}
	if (!sshNameValid(s->host, FALSE) || !sshNameValid(s->user, TRUE)) { g_ptr_array_free(a, TRUE); return NULL; }
	/* BatchMode: a password prompt would wait forever with nobody to answer it. accept-new: the
	 * first connection to a computer records its key, and a changed key is refused. */
	for (const char* const* o = (const char* const[]){ "ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15",
	                                                    "-o", "ServerAliveInterval=10", "-o", "StrictHostKeyChecking=accept-new", NULL }; *o; o++)
		g_ptr_array_add(a, g_strdup(*o));
	if (noInput) g_ptr_array_add(a, g_strdup("-n"));
	if (s->port && s->port != 22)
	{
		g_snprintf(port, sizeof port, "%d", s->port);
		g_ptr_array_add(a, g_strdup("-p"));
		g_ptr_array_add(a, g_strdup(port));
	}
	if (s->key[0])
	{
		g_ptr_array_add(a, g_strdup("-i"));
		g_ptr_array_add(a, g_strdup(s->key));
		g_ptr_array_add(a, g_strdup("-o"));
		g_ptr_array_add(a, g_strdup("IdentitiesOnly=yes"));
	}
	if (s->user[0])
	{
		g_ptr_array_add(a, g_strdup("-l"));
		g_ptr_array_add(a, g_strdup(s->user));
	}
	g_ptr_array_add(a, g_strdup("--"));
	g_ptr_array_add(a, g_strdup(s->host));
	g_ptr_array_add(a, g_strdup(remote));
	g_ptr_array_add(a, NULL);
	return a;
}

/* What a command printed, as a string that ends where the output does. */
static char* bytesText(GBytes* b)
{
	gsize n = 0;
	const char* d = b ? g_bytes_get_data(b, &n) : NULL;
	char* s = g_malloc(n + 1);

	if (n) memcpy(s, d, n);
	s[n] = 0;
	for (gsize i = 0; i < n; i++) if (!s[i]) s[i] = '?';
	return s;
}

int runCommand(const char* const* argv, const char* dir, const char* in, char** out, char** err)
{
	GSubprocessLauncher* l = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE |
	                                                   (err ? G_SUBPROCESS_FLAGS_STDERR_PIPE : G_SUBPROCESS_FLAGS_STDERR_MERGE));
	GBytes *input = g_bytes_new_static(in ? in : "", in ? strlen(in) : 0), *o = NULL, *r = NULL;
	GSubprocess* p;
	GError* e = NULL;
	int status = -1;

	*out = NULL;
	if (err) *err = NULL;
	if (dir) g_subprocess_launcher_set_cwd(l, dir);
	p = g_subprocess_launcher_spawnv(l, argv, &e);
	if (p && g_subprocess_communicate(p, input, NULL, &o, err ? &r : NULL, &e))
	{
		if (g_subprocess_get_if_exited(p)) status = g_subprocess_get_exit_status(p);
		*out = bytesText(o);
		if (err) *err = bytesText(r);
	}
	else if (err) *err = g_strdup(e->message);
	g_clear_error(&e);
	if (o) g_bytes_unref(o);
	if (r) g_bytes_unref(r);
	g_bytes_unref(input);
	if (p) g_object_unref(p);
	g_object_unref(l);
	return status;
}

/* A Windows console may answer in its own code page: anything that is not UTF-8 becomes U+FFFD
 * (the probe's answer itself is plain ASCII). */
static void makeValid(char** s)
{
	char* v = *s ? g_utf8_make_valid(*s, -1) : NULL;
	g_free(*s);
	*s = v;
}

/* runCommand for the commands above (124: out of time), with what they printed as text. */
static int run(GPtrArray* argv, const char* in, char** out, char** err)
{
	int status = runCommand((const char* const*)argv->pdata, NULL, in, out, err);
	makeValid(out);
	makeValid(err);
	return status;
}

/* The first line of what ssh said on its error output that is not one of its notices. */
static void reason(const char* err, char* out, int cap)
{
	char** lines = g_strsplit(err ? err : "", "\n", -1);

	out[0] = 0;
	for (char** l = lines; *l; l++)
	{
		g_strstrip(*l);
		if (**l && !g_str_has_prefix(*l, "**") && !strstr(*l, "Warning: Permanently added")) { g_strlcpy(out, *l, cap); break; }
	}
	g_strfreev(lines);
}

/* The probe's answer: the last {"ok":... in the output, up to the end of its line. */
static char* lastJsonLine(char* text)
{
	char *p = text, *found = NULL, *e;

	while (p && (p = strstr(p, "{\"ok\"")) != NULL) found = p++;
	if (found && (e = strchr(found, '\n')) != NULL) *e = 0;
	return found;
}

void probeMeasure(const Source* s, ProbeResult* r)
{
	int os = s->kind == KIND_LOCAL ? OS_POSIX : s->os != OS_AUTO ? s->os : s->osFound;
	char *out = NULL, *err = NULL, *line, *inLine = NULL;
	GPtrArray* argv;
	int code;

	if (s->kind == KIND_SSH)
	{
		char* ssh = g_find_program_in_path("ssh");
		if (!ssh) { r->errCode = ERR_NOSSH; return; }
		g_free(ssh);
	}

	/* which kind of system is on the other side, asked once and remembered for the session */
	if (os == OS_AUTO)
	{
		if (!(argv = command(s, "uname -s || ver", FALSE, DETECT_SECONDS))) { r->errCode = ERR_START; return; }
		code = run(argv, NULL, &out, &err);
		g_ptr_array_free(argv, TRUE);
		os = out ? detectOs(out) : OS_AUTO;
		/* a Windows whose SSH server starts PowerShell knows neither "||" nor "ver": it is asked in
		 * its own words (124 is out of time, 255 is ssh itself failing) */
		if (os == OS_AUTO && code >= 0 && code != 124 && code != 255)
		{
			g_free(out); g_free(err);
			out = err = NULL;
			if (!(argv = command(s, "echo $env:OS", FALSE, DETECT_SECONDS))) { r->errCode = ERR_START; return; }
			code = run(argv, NULL, &out, &err);
			g_ptr_array_free(argv, TRUE);
			if (out && strstr(out, "Windows_NT")) os = OS_WINDOWS;
		}
		if (os == OS_AUTO)
		{
			r->errCode = code == 124 ? ERR_TIMEOUT : code < 0 ? ERR_START : ERR_SSH;
			reason(err, r->errText, sizeof r->errText);
			g_free(out); g_free(err);
			return;
		}
		g_free(out); g_free(err);
	}
	r->osFound = os;

	/* to a Windows computer, on the command line when it fits; ssh -n then gives the other side
	 * nothing on standard input, so nothing to wait for */
	if (os == OS_WINDOWS && s->kind == KIND_SSH) inLine = psCommandLine(PROBE_WINDOWS);
	argv = command(s, inLine ? inLine : os == OS_WINDOWS ? PS_REMOTE : "python3 -", inLine != NULL, PROBE_SECONDS);
	if (!argv) { g_free(inLine); r->errCode = ERR_START; return; }
	code = run(argv, inLine ? NULL : os == OS_WINDOWS ? PROBE_WINDOWS : PROBE_POSIX, &out, &err);
	g_ptr_array_free(argv, TRUE);
	g_free(inLine);
	if (out && (line = lastJsonLine(out)) && parseProbeLine(line, r)) { r->reach = REACH_ANSWERS; g_free(out); g_free(err); return; }
	if (code == 124) r->errCode = ERR_TIMEOUT;
	else if (code < 0) r->errCode = ERR_START;
	else r->errCode = s->kind == KIND_SSH ? ERR_SSH : ERR_OTHER;
	reason(err, r->errText, sizeof r->errText);
	g_free(out);
	g_free(err);
}

/* ------------------------------------------------------------------ off, or out of reach? */

/* Runs on the last stop before the computer (this one, or the jump host ssh goes through), after
 * a line h='address': pings it and the gateway on the route to it. */
static const char REACH_SCRIPT[] =
	"if [ \"$(uname)\" = Darwin ]; then w=3000\n"
	"g=$(route -n get \"$h\" 2>/dev/null | sed -n 's/.*gateway: \\([0-9.]*\\)$/\\1/p')\n"
	"[ \"$g\" ] || g=$(route -n get default 2>/dev/null | sed -n 's/.*gateway: \\([0-9.]*\\)$/\\1/p')\n"
	"else w=3\n"
	"g=$(ip -4 route get \"$h\" 2>/dev/null | sed -n 's/.* via \\([0-9.]*\\).*/\\1/p')\n"
	"[ \"$g\" ] || g=$(ip -4 route show default 2>/dev/null | sed -n 's/.* via \\([0-9.]*\\).*/\\1/p' | sed -n 1p)\n"
	"fi\n"
	"ping -c 3 -W $w \"$h\" >/dev/null 2>&1 && echo faro:host\n"
	"[ \"$g\" ] && ping -c 3 -W $w \"$g\" >/dev/null 2>&1 && echo faro:way\n"
	"echo faro:end\n";

/* Off only when the gateway answers and the computer does not; no way for ssh when neither does. */
int parseReach(const char* out)
{
	if (!out || !strstr(out, "faro:end")) return REACH_UNKNOWN;
	return strstr(out, "faro:host") ? REACH_ANSWERS : strstr(out, "faro:way") ? REACH_OFF : REACH_NO_WAY;
}

/* The address ssh would connect to and the jump hosts on the way ("" when there are none). FALSE
 * when it goes through a command of its own, which says nothing of the way. */
gboolean sshRoute(const char* config, char** host, char** jumps)
{
	char** lines = g_strsplit(config ? config : "", "\n", -1);
	gboolean ok = TRUE;

	*host = g_strdup("");
	*jumps = g_strdup("");
	for (char** l = lines; *l; l++)
	{
		char* v = strchr(g_strstrip(*l), ' ');
		if (!v) continue;
		*v++ = 0;
		if (!strcmp(*l, "hostname")) { g_free(*host); *host = g_strdup(v); }
		else if (!strcmp(*l, "proxycommand") && strcmp(v, "none")) ok = FALSE;
		else if (!strcmp(*l, "proxyjump") && strcmp(v, "none")) { g_free(*jumps); *jumps = g_strdup(v); }
	}
	g_strfreev(lines);
	lines = g_strsplit(*jumps, ",", -1);
	for (char** l = lines; *l; l++) ok = ok && sshNameValid(*l, FALSE);
	g_strfreev(lines);
	return ok && sshNameValid(*host, FALSE);
}

/* Failures a computer that is off would give: no answer in time, or no connection. A refusal
 * comes from a computer that is on. */
gboolean mayBeOff(const ProbeResult* r)
{
	char* t = g_ascii_strdown(r->errText, -1);
	gboolean silent = !strstr(t, "denied") && !strstr(t, "refused") && !strstr(t, "verification") && !strstr(t, "resolve");

	g_free(t);
	return r->errCode == ERR_TIMEOUT || (r->errCode == ERR_SSH && silent);
}

/* Pings the computer and the way to it, waiting some seconds for the answers. */
static int checkReach(const Source* s)
{
	GPtrArray* a = command(s, "true", FALSE, "10");
	char *out = NULL, *err = NULL, *host = NULL, *jumps = NULL, *script, *last;
	int reach = REACH_UNKNOWN;

	if (!a) return REACH_UNKNOWN;
	for (guint i = 0; i + 1 < a->len; i++)       /* "ssh -T" becomes "ssh -G": only says what it would do */
		if (!strcmp(a->pdata[i], "-T")) { g_free(a->pdata[i]); a->pdata[i] = g_strdup("-G"); break; }
	run(a, NULL, &out, &err);
	g_ptr_array_free(a, TRUE);
	if (sshRoute(out, &host, &jumps))
	{
		script = g_strdup_printf("h='%s'\n%s", host, REACH_SCRIPT);
		a = g_ptr_array_new_with_free_func(g_free);
		g_ptr_array_add(a, g_strdup("timeout"));
		g_ptr_array_add(a, g_strdup("60"));
		if (!jumps[0]) { g_ptr_array_add(a, g_strdup("sh")); g_ptr_array_add(a, g_strdup("-s")); }
		else
		{
			for (const char* const* o = (const char* const[]){ "ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15",
			                                                    "-o", "StrictHostKeyChecking=accept-new", NULL }; *o; o++)
				g_ptr_array_add(a, g_strdup(*o));
			last = strrchr(jumps, ',');
			if (last)
			{
				*last = 0;
				g_ptr_array_add(a, g_strdup("-J"));
				g_ptr_array_add(a, g_strdup(jumps));
			}
			last = last ? last + 1 : jumps;
			g_ptr_array_add(a, g_strdup("--"));
			g_ptr_array_add(a, g_strconcat(strchr(last, ':') ? "ssh://" : "", last, NULL));
			g_ptr_array_add(a, g_strdup("sh -s"));
		}
		g_ptr_array_add(a, NULL);
		g_free(out); g_free(err);
		run(a, script, &out, &err);
		reach = parseReach(out);
		g_ptr_array_free(a, TRUE);
		g_free(script);
	}
	g_free(host); g_free(jumps);
	g_free(out); g_free(err);
	return reach;
}

/* Takes in the answer of a measurement. */
void usageTake(Usage* u, const ProbeResult* r, gint64 at)
{
	u->busy = 0;
	if (r->ok)
	{
		u->have = 1;
		u->last = *r;
		u->off = r->off;
		u->noSsh = r->off && r->noSsh;
		u->fails = 0;
		/* an answer kept by another computer says when it was taken; never later than now */
		u->goodAt = r->measuredAt ? MIN(r->measuredAt, at) : at;
		u->errCode = ERR_NONE;
		u->errText[0] = 0;
		return;
	}
	u->failedAt = at;
	u->fails++;
	/* a computer known to be off stays so when the way to it goes down too */
	if (r->reach == REACH_NO_WAY)
	{
		if (!u->off) u->noSsh = 1;
		u->off = 1;
	}
	else if (r->reach != REACH_UNKNOWN)
	{
		u->off = r->reach == REACH_OFF;
		u->noSsh = 0;
	}
	u->errCode = r->errCode;
	g_strlcpy(u->errText, r->errText, sizeof u->errText);
}

static void addTime(GString* o, const char* key, gint64 t)
{
	GDateTime* d = t > 0 ? g_date_time_new_from_unix_utc(t) : NULL;
	char* s = d ? g_date_time_format(d, "%Y-%m-%dT%H:%M:%SZ") : NULL;

	if (s) g_string_append_printf(o, ",\"%s\":\"%s\"", key, s);
	g_free(s);
	if (d) g_date_time_unref(d);
}

static void addText(GString* o, const char* key, const char* s)
{
	g_string_append_printf(o, ",\"%s\":\"", key);
	for (; *s; s++)
	{
		if (*s == '"' || *s == '\\') g_string_append_c(o, '\\');
		g_string_append_c(o, (guchar)*s < ' ' ? ' ' : *s);
	}
	g_string_append_c(o, '"');
}

static void addNumber(GString* o, const char* key, double v)
{
	char b[G_ASCII_DTOSTR_BUF_SIZE];
	g_string_append_printf(o, ",\"%s\":%s", key, g_ascii_dtostr(b, sizeof b, v));
}

char* usageLine(const Usage* u)
{
	const ProbeResult* r = &u->last;
	GString* o;

	if (!u->have) return NULL;
	o = g_string_new("{\"ok\":true");
	g_string_append_printf(o, ",\"measured\":%" G_GINT64_FORMAT ",\"off\":%s,\"no_ssh\":%s", u->goodAt,
	                       u->off ? "true" : "false", u->noSsh ? "true" : "false");
	addText(o, "plan", r->plan);
	if (r->hasS5h) addNumber(o, "s5h", r->s5h);
	if (r->hasWeek) addNumber(o, "week", r->week);
	addTime(o, "s5h_reset", r->s5hReset);
	addTime(o, "week_reset", r->weekReset);
	if (r->loginEnds) g_string_append_printf(o, ",\"login_ends\":%" G_GINT64_FORMAT, r->loginEnds);
	for (int i = 0; i < r->nModels; i++)
	{
		char key[16];
		g_snprintf(key, sizeof key, "m%d_name", i + 1);
		addText(o, key, r->model[i].name);
		g_snprintf(key, sizeof key, "m%d", i + 1);
		addNumber(o, key, r->model[i].pct);
		g_snprintf(key, sizeof key, "m%d_reset", i + 1);
		addTime(o, key, r->model[i].reset);
	}
	g_string_append_c(o, '}');
	return g_string_free(o, FALSE);
}

typedef struct { Source src; int fails; ProbeDone done; gpointer data; ProbeResult* r; } Job;

static void work(GTask* task, gpointer src, gpointer data, GCancellable* c)
{
	Job* j = data;

	(void)src; (void)c;
	j->r = g_new0(ProbeResult, 1);
	j->r->id = j->src.id;
	probeMeasure(&j->src, j->r);
	if (!j->r->ok && !j->r->errCode) j->r->errCode = ERR_OTHER;
	if (!j->r->ok && !j->r->reach && j->fails + 1 >= FAILS_BEFORE_PING && mayBeOff(j->r)) j->r->reach = checkReach(&j->src);
	g_task_return_boolean(task, TRUE);
}

static void finished(GObject* src, GAsyncResult* res, gpointer data)
{
	Job* j = data;

	(void)src; (void)res;
	j->done(j->r, j->data);
	g_free(j);
}

void probeStart(const Source* s, int fails, ProbeDone done, gpointer data)
{
	Job* j = g_new0(Job, 1);
	GTask* t;

	j->src = *s;
	j->fails = fails;
	j->done = done;
	j->data = data;
	t = g_task_new(NULL, NULL, finished, j);
	g_task_set_task_data(t, j, NULL);
	g_task_run_in_thread(t, work);
	g_object_unref(t);
}
