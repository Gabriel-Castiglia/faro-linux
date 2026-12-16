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
	const char* ok = jsonAt(text, "ok");
	double v;

	if (!ok) return 0;
	r->ok = g_str_has_prefix(ok, "true");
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
	if (out && (line = lastJsonLine(out)) && parseProbeLine(line, r)) { g_free(out); g_free(err); return; }
	if (code == 124) r->errCode = ERR_TIMEOUT;
	else if (code < 0) r->errCode = ERR_START;
	else r->errCode = s->kind == KIND_SSH ? ERR_SSH : ERR_OTHER;
	reason(err, r->errText, sizeof r->errText);
	g_free(out);
	g_free(err);
}

typedef struct { Source src; ProbeDone done; gpointer data; ProbeResult* r; } Job;

static void work(GTask* task, gpointer src, gpointer data, GCancellable* c)
{
	Job* j = data;

	(void)src; (void)c;
	j->r = g_new0(ProbeResult, 1);
	j->r->id = j->src.id;
	probeMeasure(&j->src, j->r);
	if (!j->r->ok && !j->r->errCode) j->r->errCode = ERR_OTHER;
	g_task_return_boolean(task, TRUE);
}

static void finished(GObject* src, GAsyncResult* res, gpointer data)
{
	Job* j = data;

	(void)src; (void)res;
	j->done(j->r, j->data);
	g_free(j);
}

void probeStart(const Source* s, ProbeDone done, gpointer data)
{
	Job* j = g_new0(Job, 1);
	GTask* t;

	j->src = *s;
	j->done = done;
	j->data = data;
	t = g_task_new(NULL, NULL, finished, j);
	g_task_set_task_data(t, j, NULL);
	g_task_run_in_thread(t, work);
	g_object_unref(t);
}
