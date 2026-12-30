/**
  selftest.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  faro --selftest: known answers for the parts that need no network and no window (reading what
  the probes print, times, plan names, names allowed on an ssh command line, versions, releases
  and signatures). tools/audit_sources.py checks the string table. The exit code is the number
  of failures.
**/

#include "faro.h"

static int gFails, gCount;

static void check(const char* what, gboolean ok)
{
	gCount++;
	if (!ok) gFails++;
	g_print("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

static gboolean same(const char* a, const char* b) { return a && b && !strcmp(a, b); }

static void probeAnswers(void)
{
	ProbeResult r;
	char w[48];

	memset(&r, 0, sizeof r);
	check("probe line: a good answer",
	      parseProbeLine("{\"ok\":true,\"plan\":\"max\",\"tier\":\"default_claude_max_5x\","
	                     "\"login_ends\":1799409560,\"s5h\":2.0,\"s5h_reset\":\"2026-12-14T00:59:59.927482+00:00\","
	                     "\"week\":39.0,\"week_reset\":\"2026-12-14T23:59:59.927536+00:00\"}", &r) && r.ok);
	check("probe line: both percentages", r.hasS5h && r.s5h == 2.0 && r.hasWeek && r.week == 39.0);
	check("probe line: reset times in Unix time", r.s5hReset == 1797209999LL && r.weekReset == 1797292799LL);
	check("probe line: sign-in end and plan", r.loginEnds == 1799409560LL && same(r.plan, "Max 5x"));
	check("probe line: no model limits", r.nModels == 0);

	memset(&r, 0, sizeof r);
	check("probe line: two model limits",
	      parseProbeLine("{\"ok\":true,\"week\":4.0,\"m1_name\":\"Fable\",\"m1\":12.5,"
	                     "\"m1_reset\":\"2026-12-20T12:00:00+00:00\",\"m2_name\":\"Opus\",\"m2\":3}", &r)
	      && r.nModels == 2 && same(r.model[0].name, "Fable") && r.model[0].pct == 12.5
	      && r.model[0].reset == parseIsoTime("2026-12-20T12:00:00Z") && same(r.model[1].name, "Opus") && r.model[1].pct == 3);

	memset(&r, 0, sizeof r);
	check("probe line: no 5-hour session open",
	      parseProbeLine("{\"ok\":true,\"plan\":\"max\",\"week\":4.0,\"week_reset\":\"2026-12-20T11:59:59+00:00\"}", &r)
	      && r.ok && !r.hasS5h && r.hasWeek);
	memset(&r, 0, sizeof r);
	check("probe line: not signed in",
	      parseProbeLine("{\"ok\":false,\"error\":\"NOLOGIN\"}", &r) && !r.ok && r.errCode == ERR_NOLOGIN);
	memset(&r, 0, sizeof r);
	check("probe line: network error, spaces after the colons",
	      parseProbeLine("{\"ok\": false, \"error\": \"NET timed out\"}", &r) && r.errCode == ERR_NET
	      && same(r.errText, "NET timed out"));
	memset(&r, 0, sizeof r);
	check("probe line: anything else is not an answer", !parseProbeLine("not json", &r));

	{
		ProbeResult kept, no;
		Usage u;
		char *host = NULL, *jumps = NULL;
		gboolean ok, grey, still, back;

		memset(&kept, 0, sizeof kept);
		check("probe line: numbers kept for a computer that is switched off",
		      parseProbeLine("{\"ok\":true,\"week\":15,\"measured\":1798012291,\"off\":true}", &kept) && kept.off
		      && kept.measuredAt == 1798012291LL && !r.off && !r.measuredAt);
		check("reach: off only when the way answers and the computer does not", parseReach("faro:way\nfaro:end\n") == REACH_OFF
		      && parseReach("faro:host\nfaro:way\nfaro:end\n") == REACH_ANSWERS && parseReach("faro:end\n") == REACH_NO_WAY
		      && parseReach("faro:way\n") == REACH_UNKNOWN && parseReach(NULL) == REACH_UNKNOWN);
		ok = sshRoute("host pc\nhostname 192.0.2.9\nproxyjump one,alex@two:2222\n", &host, &jumps)
		     && same(host, "192.0.2.9") && same(jumps, "one,alex@two:2222");
		g_free(host); g_free(jumps);
		ok = ok && !sshRoute("hostname x\nproxycommand nc %h %p\n", &host, &jumps);
		g_free(host); g_free(jumps);
		ok = ok && !sshRoute("hostname a;b\n", &host, &jumps);
		g_free(host); g_free(jumps);
		check("reach: the address and the jump hosts ssh would use", ok);
		memset(&no, 0, sizeof no);
		no.errCode = ERR_SSH;
		g_strlcpy(no.errText, "Connection timed out during banner exchange", sizeof no.errText);
		ok = mayBeOff(&no);
		g_strlcpy(no.errText, "alex@192.0.2.9: Permission denied (publickey).", sizeof no.errText);
		check("reach: a refusal comes from a computer that is on", ok && !mayBeOff(&no));
		memset(&u, 0, sizeof u);
		no.reach = REACH_OFF;
		usageTake(&u, &no, 2000);
		grey = u.off && !u.have && u.fails == 1;
		no.reach = REACH_UNKNOWN;
		usageTake(&u, &no, 3000);
		still = u.off;
		no.reach = REACH_ANSWERS;
		usageTake(&u, &no, 4000);
		back = !u.off && u.fails == 3;
		check("switched off: stays so while nothing is known, and ends with any answer", grey && still && back);
		no.reach = REACH_NO_WAY;
		usageTake(&u, &no, 5000);
		no.reach = REACH_UNKNOWN;
		usageTake(&u, &no, 6000);
		grey = u.off && u.noSsh;
		no.reach = REACH_ANSWERS;
		usageTake(&u, &no, 7000);
		back = !u.off && !u.noSsh;
		no.reach = REACH_OFF;
		usageTake(&u, &no, 8000);
		no.reach = REACH_NO_WAY;
		usageTake(&u, &no, 9000);
		check("no way for ssh: grey until anything answers; a computer known to be off stays switched off",
		      grey && back && u.off && !u.noSsh);
		usageTake(&u, &kept, 1798020000LL);
		check("switched off: the age is that of the numbers", u.off && u.have && !u.fails && u.goodAt == 1798012291LL);
		{
			ProbeResult back2;
			Usage v;
			char* line;
			u.last.nModels = 1;
			g_strlcpy(u.last.model[0].name, "Fa\"ble", sizeof u.last.model[0].name);
			u.last.model[0].pct = 12.5;
			u.last.model[0].reset = 1797292799LL;
			u.last.s5hReset = 1797209999LL;
			g_strlcpy(u.last.plan, "Max 5x", sizeof u.last.plan);
			line = usageLine(&u);
			memset(&back2, 0, sizeof back2);
			memset(&v, 0, sizeof v);
			ok = parseProbeLine(line, &back2) && back2.ok;
			usageTake(&v, &back2, 1798020000LL);
			g_free(line);
			check("last answers: written and read back", ok && v.off && v.goodAt == u.goodAt && v.last.week == u.last.week
			      && v.last.hasWeek && !v.last.hasS5h && v.last.s5hReset == 1797209999LL && same(v.last.plan, "Max 5x")
			      && v.last.nModels == 1 && same(v.last.model[0].name, "Fa\"ble") && v.last.model[0].pct == 12.5
			      && v.last.model[0].reset == 1797292799LL);
		}
	}

	check("time: the epoch", parseIsoTime("1970-01-01T00:00:00Z") == 0);
	check("time: an offset", parseIsoTime("2026-12-14T09:00:00+09:00") == parseIsoTime("2026-12-14T00:00:00+00:00"));
	check("time: a leap day, fractions and a negative offset", parseIsoTime("2024-02-29T12:00:00.5-03:00") == 1709218800LL);
	check("time: nonsense is 0", parseIsoTime("2026-13-01T00:00:00Z") == 0 && parseIsoTime("") == 0);

	planLabel("team", "default_claude_max_5x", w, sizeof w);
	check("plan: Team 5x", same(w, "Team 5x"));
	planLabel("max", "default_claude_max_20x", w, sizeof w);
	check("plan: Max 20x", same(w, "Max 20x"));
	planLabel("pro", "default_claude_ai", w, sizeof w);
	check("plan: Pro, no multiplier", same(w, "Pro"));

	check("system: Linux and macOS", detectOs("Linux\n") == OS_POSIX && detectOs("Darwin\r\n") == OS_POSIX);
	check("system: Windows", detectOs("\r\nMicrosoft Windows [Version 10.0.26100.4652]\r\n") == OS_WINDOWS);
	check("system: Windows, asked through PowerShell", detectOs("Windows_NT\r\n") == OS_WINDOWS);
	check("system: no answer", detectOs("") == OS_AUTO);

	check("ssh names: host names and addresses",
	      sshNameValid("build-server.local", FALSE) && sshNameValid("192.0.2.21", FALSE) && sshNameValid("fe80::1%eth0", FALSE));
	check("ssh names: options, spaces and separators are refused",
	      !sshNameValid("-oProxyCommand=x", FALSE) && !sshNameValid("a b", FALSE) && !sshNameValid("a;b", FALSE)
	      && !sshNameValid("", FALSE) && sshNameValid("", TRUE));

	{
		char* line = psCommandLine("# note\r\n\r\n  $a = 1\r\n\t# more\r\nb\n");
		char* big = g_strnfill(3100, 'a');
		char* none = psCommandLine(big);
		check("probe line: the Windows probe, without comments, in UTF-16 and base64",
		      same(line, "powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand IAAgACQAYQAgAD0AIAAxAAoAYgA="));
		check("probe line: a probe that does not fit goes on standard input", none == NULL);
		g_free(line);
		g_free(none);
		g_free(big);
	}
}

static void updates(void)
{
	/* real signatures by the first release key: fixed test vectors, whose texts must stay exactly as
	 * they were signed */
	const char* data = "release signature self-test";
	const char* dataSig = "HaLluI+PRtEKtKsdaz1kJSJrVOsOJ60e+t56kN1xFf+7WCYqiqP9QxSjo5hc6QY8LYybYEDxsqvATYyZVw3gJQ==\n";
	const char* package = "selftest\n";
	const char* packageSig = "GhCAcVP6HGdwlVXbVqRvL+P1RXzHWmn9ThNbJEG/FnjiUgEWrfs7N7m9L/BquDuM5fCC9wvfPXjs+AeOj/ZFqg==";
	const char* json = "{\"tag_name\": \"v1.1.0\", \"html_url\": \"https://example.org/r\", \"assets\": ["
	                   "{\"name\": \"faro_1.1.0_amd64.deb\", \"browser_download_url\": \"https://example.org/d\"},"
	                   "{\"name\": \"plain\", \"browser_download_url\": \"http://example.org/p\"}]}";
	char* changed = g_strdup(data);
	char* digest = g_compute_checksum_for_string(G_CHECKSUM_SHA256, package, -1);
	char* other = g_compute_checksum_for_string(G_CHECKSUM_SHA256, data, -1);
	gsize n = strlen(data);
	char* deb = debAssetName("9.9.9");
	Release* r = releaseParse(json, NULL);
	int c1 = 9, c2 = 0;

	/* the same checks as in Faro for Windows */
	check("versions: v2.1.0 is newer than 2.0.2", versionNewer("v2.1.0", "2.0.2"));
	check("versions: 2.0.10 is newer than 2.0.9 (numbers, not text)", versionNewer("2.0.10", "2.0.9"));
	check("versions: V3.0 is newer than 2.9.9", versionNewer("V3.0", "2.9.9"));
	check("versions: four parts, the fourth counts", versionNewer("1.2.3.4", "1.2.3"));
	check("versions: 2.1 and 2.1.0 are the same (a missing part is zero)", !versionNewer("2.1.0", "2.1") && !versionNewer("2.1", "2.1.0"));
	check("versions: the same version is not newer", !versionNewer("v2.1.0", "2.1.0"));
	check("versions: an older version is not newer", !versionNewer("v2.0.2", "2.1.0"));
	check("versions: a tag with a suffix is not a version", !versionNewer("v2.2.0-beta", "2.1.0"));
	check("versions: a single number is not a version", !versionNewer("3", "2.1.0"));
	check("versions: an empty tag or a word is not a version", !versionNewer("", "2.1.0") && !versionNewer("garbage", "2.1.0"));
	check("versions: five parts are not a version", !versionNewer("1.2.3.4.5", "1.0"));
	check("versions: a number of ten digits, or a dot at the end, is not a version",
	      !versionNewer("1.1234567890", "1.0") && !versionNewer("2.", "1.0"));
	check("versions: compared with the one installed", versionCompare("2.1", "2.1.0", &c1) && c1 == 0 &&
	      versionCompare("1.9", "2.0", &c2) && c2 < 0);
	changed[0] ^= 1;
	check("signature: a known one, for exactly those bytes",
	      releaseSigned((const guint8*)data, n, dataSig) && !releaseSigned((const guint8*)changed, n, dataSig));
	check("signature: none, or nonsense, is refused",
	      !releaseSigned((const guint8*)data, n, "") && !releaseSigned((const guint8*)data, n, NULL)
	      && !releaseSigned((const guint8*)data, n, "not base64!"));
	check("signed release: this program, this version, this package", packageSigned(RELEASE_ID, "0.0.1", digest, packageSig));
	check("signed release: another program is refused", !packageSigned("faro-windows", "0.0.1", digest, packageSig));
	check("signed release: another version is refused", !packageSigned(RELEASE_ID, "0.0.2", digest, packageSig));
	check("signed release: another package is refused", !packageSigned(RELEASE_ID, "0.0.1", other, packageSig));
	check("signed release: another signature, or none, is refused",
	      !packageSigned(RELEASE_ID, "0.0.1", digest, dataSig) && !packageSigned(RELEASE_ID, "0.0.1", digest, NULL));
	check("the package name of a version", same(deb, "faro_9.9.9_amd64.deb"));
	check("a release from GitHub: its tag, page and files",
	      r && same(r->tag, "v1.1.0") && same(r->page, "https://example.org/r")
	      && same(releaseAsset(r, "faro_1.1.0_amd64.deb"), "https://example.org/d") && !releaseAsset(r, "other"));
	check("a release from GitHub: an address without https is left out", r && !releaseAsset(r, "plain"));
	releaseFree(r);
	g_free(changed); g_free(digest); g_free(other); g_free(deb);
}

static void texts(void)
{
	gboolean ok = TRUE;
	int keep = gCfg.lang;

	for (int l = 0; l < LANG_COUNT; l++)
	{
		gCfg.lang = l;
		for (int i = 0; i < S_COUNT; i++)
			if (!T(i)[0]) { ok = FALSE; g_print("      language %d, text %d is empty\n", l, i); }
	}
	gCfg.lang = keep;
	check("every text exists in the three languages", ok);

	{
		char b[8];
		copyText(b, "\u65E5\u672C\u8A9E", sizeof b);       /* 9 bytes: two characters fit */
		check("a long text is cut between characters", same(b, "\u65E5\u672C"));
		copyText(b, "abcdefghi", sizeof b);
		check("a long text fills the room there is", same(b, "abcdefg"));
	}
}

static void pings(void)
{
	PingPlan p = { 0 };
	PingWindow w[MAX_WINDOWS];
	int opens[MAX_PINGS], n, mw, mh;
	char* t;

	p.workFrom = 9 * 60;
	p.workTo = 18 * 60;
	pingSuggest(&p);
	check("pings: suggested for 9 to 18 at 05:00, 10:01 and 15:03", p.n == 3 && p.at[0] == 300 && p.at[1] == 601 && p.at[2] == 903);
	n = pingWindows(&p, 1, w, MAX_WINDOWS, opens);
	check("pings: each opens its window", n == 3 && w[0].start == 300 && w[1].start == 600 &&
	      w[2].start == 900 && w[2].end == 1200 && opens[0] == 0 && opens[1] == 1 && opens[2] == 2);
	check("pings: the minutes of each window in the working hours", w[0].work == 60 && w[1].work == 300 && w[2].work == 180);
	check("pings: three fresh limits instead of two", pingFreshLimits(&p, 1) == 3 && pingFreshLimits(&p, 0) == 2);
	p.enabled = 1;
	p.days = WORKDAYS;
	check("pings: a window that ends at 06:00 leaves one more ping, for three fresh limits", pingRetryHelps(&p, 4, 6 * 60 + 1));
	check("pings: one that ends at 08:10 leaves none, the day has two fresh limits either way", !pingRetryHelps(&p, 4, 8 * 60 + 11));
	check("pings: one that ends at 04:00 leaves none, the ping of 05:00 is still ahead", !pingRetryHelps(&p, 0, 4 * 60 + 1));
	check("pings: none on a day out of the plan", !pingRetryHelps(&p, 5, 6 * 60 + 1));
	p.enabled = 0;
	check("pings: none when they are off", !pingRetryHelps(&p, 4, 6 * 60 + 1));
	t = pingTimesText(&p);
	check("pings: kept as text", same(t, "05:00 10:01 15:03"));
	g_free(t);

	{
		int days = -1;
		p.enabled = 1;
		p.days = WORKDAYS;
		check("pings: the next one, later today", pingNext(&p, 0, 9 * 60, &days) == 601 && days == 0);
		check("pings: after Friday's last one, Monday's first", pingNext(&p, 4, 16 * 60, &days) == 300 && days == 3);
		check("pings: none on Saturday, so Monday's", pingNext(&p, 5, 3 * 60, &days) == 300 && days == 2);
		p.enabled = 0;
		check("pings: none when they are off", pingNext(&p, 0, 0, &days) == -1);
	}

	p.n = 1;
	p.at[0] = 5 * 60 + 20;
	n = pingWindows(&p, 1, w, MAX_WINDOWS, opens);
	check("pings: a window counts from the minute that opens it, not from the full hour", n == 3 && w[0].start == 320 &&
	      w[0].end == 620 && w[1].start == 620 && w[2].start == 920 && opens[0] == 0);

	p.n = 2;
	p.at[0] = 5 * 60;
	p.at[1] = 7 * 60;
	pingWindows(&p, 1, w, MAX_WINDOWS, opens);
	check("pings: one inside an open window sends nothing", opens[0] == 0 && opens[1] == -1);
	p.at[0] = 60;
	p.at[1] = 22 * 60 + 30;
	pingWindows(&p, 1, w, MAX_WINDOWS, opens);
	check("pings: the window of the evening before is still open after midnight", opens[0] == -1 && opens[1] >= 0);
	pingParseTimes(&p, "10:30, 10:30 25:00 01:00 junk");
	check("pings: read back sorted, without repeats or nonsense", p.n == 2 && p.at[0] == 60 && p.at[1] == 630);

	layoutLargest(600, 400, 1920, 1080, &mw, &mh);
	check("windows: a third larger at most", mw == 810 && mh == 540);
	layoutLargest(600, 900, 1366, 1000, &mw, &mh);
	check("windows: never past the screen", mw == 810 && mh == 1000);
	layoutLargest(1500, 900, 1366, 768, &mw, &mh);
	check("windows: a screen smaller than the window gives all it has", mw == 1366 && mh == 768);
}

int runSelfTest(void)
{
	probeAnswers();
	pings();
	updates();
	texts();
	g_print("%s: %d of %d checks failed\n", gFails ? "FAILED" : "PASSED", gFails, gCount);
	return gFails;
}
