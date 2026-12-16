/**
  update.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  New versions that install themselves. "Check for updates" in the menu, and once a day by
  itself when the user agreed to it. When GitHub has a newer release, one question (Update now /
  What's new / Later), and then everything happens alone: the package is downloaded with its
  signature (faro_<version>_<arch>.deb.sigv2, made with one of the two release keys), which covers
  the program, the version offered and the SHA-256 of the package; a package without a valid one
  is deleted and never installed. pkexec, which asks for the administrator password, copies it
  out of the user's reach, makes sure that it is still the package that was checked, and installs
  that copy with apt-get; then Faro closes and the new version starts, and says so. A copy that
  was not installed from the package only offers the download page.
**/

#include "faro.h"

#include <errno.h>
#include <gnutls/abstract.h>
#include <gnutls/crypto.h>
#include <gnutls/gnutls.h>
#include <glib/gstdio.h>
#include <unistd.h>

/* X||Y of the two release keys (P-256, public; shared with the Windows build), in base64. */
static const char* const RELEASE_KEYS[2] = {
	"A6RpVoY34Wts4tIWkpmbD8BsdZrjb8GXnlS79HO90GfcAPr+dCWy96twq4qxdU8uWPDcJmgyp1UJIc2hLUbEiw==",
	"NE/n9pyImBDUa2NzbD1Yj1H8sVFtEyS4ohI5rWthYucqnl/jJLAin9GpIB6+HC0LCNDGPLx4CF8Crp77+6123g==",
};

#define DAY  (24 * 3600)
#define INSTALLED_PATH "/usr/bin/faro"

static gboolean gUpdating;              /* a check or a download is running */
static gboolean gRelaunch;
typedef struct { gboolean interactive; Release* r; char* error; } Check;
static Check* gChecking;                /* the check running, if any (only the main loop's thread uses it) */

/* ------------------------------------------------------------------ signatures */

/* An unsigned big-endian number as ASN.1 wants it: a leading zero when the top bit is set. */
static gnutls_datum_t positive(const guint8* p, unsigned n, guint8* buf)
{
	gnutls_datum_t d;
	unsigned off = p[0] & 0x80 ? 1 : 0;
	buf[0] = 0;
	memcpy(buf + off, p, n);
	d.data = buf;
	d.size = n + off;
	return d;
}

/* ECDSA P-256 with SHA-256; the signature is base64 of r||s (64 bytes), the key base64 of X||Y. */
static gboolean signatureValid(const guint8* data, gsize len, const char* sigBase64, const char* keyBase64)
{
	gsize sl = 0, kl = 0;
	guint8 *sig = NULL, *key = NULL;
	guint8 bx[33], by[33], br[33], bs[33];
	gnutls_pubkey_t pk = NULL;
	gnutls_datum_t x, y, r, s, der = { NULL, 0 }, msg;
	gboolean ok = FALSE;
	char* clean;

	if (!data || !sigBase64 || !keyBase64) return FALSE;
	clean = g_strstrip(g_strdup(sigBase64));
	if (*clean) sig = g_base64_decode(clean, &sl);
	g_free(clean);
	key = g_base64_decode(keyBase64, &kl);
	if (sl != 64 || kl != 64) goto out;
	x = positive(key, 32, bx); y = positive(key + 32, 32, by);
	r = positive(sig, 32, br); s = positive(sig + 32, 32, bs);
	if (gnutls_pubkey_init(&pk) < 0) goto out;
	if (gnutls_pubkey_import_ecc_raw(pk, GNUTLS_ECC_CURVE_SECP256R1, &x, &y) < 0) goto out;
	if (gnutls_encode_rs_value(&der, &r, &s) < 0) goto out;
	msg.data = (unsigned char*)data;
	msg.size = len;
	ok = gnutls_pubkey_verify_data2(pk, GNUTLS_SIGN_ECDSA_SHA256, 0, &msg, &der) >= 0;
out:
	if (der.data) gnutls_free(der.data);
	if (pk) gnutls_pubkey_deinit(pk);
	g_free(sig);
	g_free(key);
	return ok;
}

gboolean releaseSigned(const guint8* data, gsize len, const char* sigBase64)
{
	for (unsigned i = 0; i < G_N_ELEMENTS(RELEASE_KEYS); i++)
		if (signatureValid(data, len, sigBase64, RELEASE_KEYS[i])) return TRUE;
	return FALSE;
}

gboolean packageSigned(const char* id, const char* version, const char* sha256, const char* sigBase64)
{
	char* line = g_strdup_printf("%s %s %s", id, version, sha256);
	gboolean ok = releaseSigned((const guint8*)line, strlen(line), sigBase64);

	g_free(line);
	return ok;
}

/* The package of a version, as tools/make_deb.sh names it: Faro is published for amd64 only. */
char* debAssetName(const char* version)
{
	return g_strdup_printf("faro_%s_amd64.deb", version);
}

/* Whether a file is the package of this program and version that sig was made for. *sha256 (when
 * given; g_free it) is the digest of the very bytes that were checked, NULL when it is not. */
static gboolean fileSigned(const char* path, const char* version, const char* sig, char** sha256)
{
	char *data = NULL, *digest = NULL;
	gsize len = 0;
	gboolean ok = FALSE;

	if (g_file_get_contents(path, &data, &len, NULL))
	{
		digest = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (guint8*)data, len);
		ok = packageSigned(RELEASE_ID, version, digest, sig);
	}
	if (sha256) *sha256 = ok ? g_strdup(digest) : NULL;
	g_free(digest);
	g_free(data);
	return ok;
}

/* Only the program the package installed can be replaced by a newer package. */
static gboolean installedCopy(void)
{
	char* self = g_file_read_link("/proc/self/exe", NULL);
	gboolean ok = self && !strcmp(self, INSTALLED_PATH);
	g_free(self);
	return ok;
}

static gboolean due(gint64 last)
{
	return now() - last >= DAY || last > now();
}

static char* pendingFile(void)
{
	return g_build_filename(gConfigDir, "update-pending.txt", NULL);
}

static void finish(const char* message)
{
	gUpdating = FALSE;
	setStatusText(NULL);
	if (message) showMessage(NULL, message);
}

/* ------------------------------------------------------------------ installing */

typedef struct {
	char* version;
	char* debUrl;
	char* sigUrl;
	char* page;
	char* dir;                          /* a private folder for the package */
	char* deb;
	char* sig;
	char* error;
} Install;

static void installFree(Install* in)
{
	if (in->deb) g_unlink(in->deb);
	if (in->dir) g_rmdir(in->dir);
	g_free(in->version); g_free(in->debUrl); g_free(in->sigUrl); g_free(in->page);
	g_free(in->dir); g_free(in->deb); g_free(in->sig); g_free(in->error);
	g_free(in);
}

static void installFailed(Install* in, const char* why)
{
	char* msg = TR(S_UPD_FAILED, why);
	char* pf = pendingFile();
	g_unlink(pf);
	g_free(pf);
	finish(msg);
	g_free(msg);
	installFree(in);
}

static void aptDone(GObject* src, GAsyncResult* res, gpointer data)
{
	Install* in = data;
	GSubprocess* p = G_SUBPROCESS(src);

	if (g_subprocess_wait_finish(p, res, NULL) && g_subprocess_get_successful(p))
	{
		/* the new Faro starts once this one has closed (main) */
		gRelaunch = TRUE;
		installFree(in);
		quitFaro();
	}
	else
	{
		char* pf = pendingFile();
		char* msg = TR(S_UPD_NOT_INSTALLED, in->version, FARO_VERSION_STR);
		g_unlink(pf);
		g_free(pf);
		finish(msg);
		g_free(msg);
		installFree(in);
	}
	g_object_unref(p);
}

/* Run as root by pkexec, with the package ($1) and the SHA-256 of what was checked ($2). The package
 * is in a folder of the user, where any program of that user can replace it while the password is
 * being typed: it is copied where only root can write, the copy is compared, and the copy is what
 * gets installed. The folder is opened to reading for apt's own user. */
static const char INSTALL_SCRIPT[] =
	"umask 022; d=$(mktemp -d) || exit 1\n"
	"chmod 755 \"$d\" && cp -- \"$1\" \"$d/faro.deb\" && echo \"$2  $d/faro.deb\" | sha256sum -c --status && "
	"apt-get install -y \"$d/faro.deb\"\n"
	"r=$?; rm -rf -- \"$d\"; exit $r";

static void runInstaller(Install* in)
{
	GError* err = NULL;
	GSubprocess* p;
	char *pf = pendingFile(), *sha256;

	/* checked again: some time may have passed since the download */
	if (!fileSigned(in->deb, in->version, in->sig, &sha256)) { g_free(pf); installFailed(in, T(S_UPD_BADSIG)); return; }
	setStatusText(T(S_UPD_INSTALLING));
	/* the version it is going to install, so the Faro that opens next can say whether it worked */
	if (g_mkdir_with_parents(gConfigDir, 0700) == 0) g_file_set_contents(pf, in->version, -1, NULL);
	g_free(pf);
	p = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &err,
	                     "pkexec", "sh", "-c", INSTALL_SCRIPT, "sh", in->deb, sha256, NULL);
	g_free(sha256);
	if (!p) { installFailed(in, err->message); g_error_free(err); return; }
	g_subprocess_wait_async(p, NULL, aptDone, in);
}

typedef struct { char* version; int pct; } Note;

static gboolean showProgress(gpointer data)
{
	Note* n = data;
	char amount[16], *t;

	if (n->pct >= 0) g_snprintf(amount, sizeof amount, "%d %%", n->pct);
	else g_strlcpy(amount, "\xE2\x80\xA6", sizeof amount);
	t = TR(S_UPD_DOWNLOADING, n->version, amount);
	setStatusText(t);
	g_free(t);
	g_free(n->version);
	g_free(n);
	return G_SOURCE_REMOVE;
}

static void progress(int pct, gpointer data)
{
	Install* in = data;
	Note* n = g_new0(Note, 1);
	n->version = g_strdup(in->version);
	n->pct = pct;
	g_idle_add(showProgress, n);
}

static void downloadPackage(GTask* task, gpointer src, gpointer data, GCancellable* c)
{
	Install* in = data;
	GError* err = NULL;
	GBytes* sig;

	(void)src; (void)c;
	/* the signature first: without a valid one, nothing is installed */
	if (!(sig = netGet(in->sigUrl, &err)))
	{
		/* listed in the release, but not there: as good as no signature */
		in->error = g_strdup(g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_FOUND) ? T(S_UPD_BADSIG) : err->message);
		g_error_free(err);
	}
	else
	{
		in->sig = g_strndup(g_bytes_get_data(sig, NULL), g_bytes_get_size(sig));
		g_bytes_unref(sig);
		if (!netDownload(in->debUrl, in->deb, progress, in, &err)) { in->error = g_strdup(err->message); g_error_free(err); }
		else if (!fileSigned(in->deb, in->version, in->sig, NULL)) in->error = g_strdup(T(S_UPD_BADSIG));
	}
	g_task_return_boolean(task, TRUE);
}

static void packageReady(GObject* src, GAsyncResult* res, gpointer data)
{
	Install* in = data;

	(void)src; (void)res;
	if (in->error) { char* e = g_strdup(in->error); installFailed(in, e); g_free(e); return; }
	runInstaller(in);
}

static void openPage(Install* in)
{
	openUri(in->page ? in->page : "https://" FARO_REPO_STR "/releases/latest");
}

/* Buttons: 0 Later, 1 What's new, 2 Update now. */
static void onNewVersion(int choice, gpointer data)
{
	Install* in = data;
	GTask* t;
	char* name;

	if (choice == 1) openPage(in);
	if (choice != 2) { finish(NULL); installFree(in); return; }
	in->dir = g_dir_make_tmp("faro-update-XXXXXX", NULL);
	if (!in->dir) { installFailed(in, g_strerror(errno)); return; }
	name = debAssetName(in->version);
	in->deb = g_build_filename(in->dir, name, NULL);
	g_free(name);
	t = g_task_new(NULL, NULL, packageReady, in);
	g_task_set_task_data(t, in, NULL);
	g_task_run_in_thread(t, downloadPackage);
	g_object_unref(t);
}

/* Buttons: 0 Later, 1 Open the page. */
static void onPageOnly(int choice, gpointer data)
{
	Install* in = data;
	if (choice == 1) openPage(in);
	finish(NULL);
	installFree(in);
}

/* ------------------------------------------------------------------ asking GitHub */

static void askGitHub(GTask* task, gpointer src, gpointer data, GCancellable* c)
{
	Check* ch = data;
	GError* err = NULL;

	(void)src; (void)c;
	ch->r = releaseLatest(FARO_REPO, &err);
	if (!ch->r) { ch->error = g_strdup(err->message); g_error_free(err); }
	g_task_return_boolean(task, TRUE);
}

static void checked(GObject* src, GAsyncResult* res, gpointer data)
{
	Check* ch = data;
	Release* r = ch->r;

	(void)src; (void)res;
	gChecking = NULL;
	/* the check of the day is done once GitHub has answered; one that failed, for want of a network
	 * for example, is tried again at the next hour */
	if (r) { gCfg.lastUpdateCheck = now(); configSave(); }
	if (!r)
	{
		char* m = ch->interactive ? TR(S_UPD_ERROR, ch->error) : NULL;
		finish(m);
		g_free(m);
	}
	else if (!versionNewer(r->tag, FARO_VERSION_STR))
	{
		char* m = ch->interactive ? TR(S_UPD_UPTODATE, FARO_VERSION_STR) : NULL;
		finish(m);
		g_free(m);
	}
	else
	{
		Install* in = g_new0(Install, 1);
		const char* tag = r->tag[0] == 'v' || r->tag[0] == 'V' ? r->tag + 1 : r->tag;
		char *deb = debAssetName(tag), *sig = g_strconcat(deb, ".sigv2", NULL), *text;

		in->version = g_strdup(tag);
		in->page = g_strdup(r->page);
		if (releaseAsset(r, deb) && releaseAsset(r, sig))
		{
			in->debUrl = g_strdup(releaseAsset(r, deb));
			in->sigUrl = g_strdup(releaseAsset(r, sig));
		}
		setStatusText(NULL);
		if (in->debUrl && installedCopy())
		{
			const char* buttons[] = { T(S_UPD_LATER), T(S_UPD_NOTES), T(S_UPD_NOW), NULL };
			char *head = TR(S_UPD_ASK_HEAD, in->version), *body = TR(S_UPD_ASK, FARO_VERSION_STR);
			text = g_strdup_printf("%s\n\n%s", head, body);
			ask(NULL, text, buttons, onNewVersion, in);
			g_free(head);
			g_free(body);
		}
		else
		{
			/* a release without a signed package for this computer, or a copy not installed from one */
			const char* buttons[] = { T(S_UPD_LATER), T(S_UPD_NOTES), NULL };
			text = TR(in->debUrl ? S_UPD_PORTABLE : S_UPD_AVAILABLE, in->version, FARO_VERSION_STR);
			ask(NULL, text, buttons, onPageOnly, in);
		}
		g_free(text);
		g_free(deb);
		g_free(sig);
	}
	releaseFree(r);
	g_free(ch->error);
	g_free(ch);
}

/* interactive: asked from the menu, so it says what it found; the daily check only speaks when
 * there is a new version, and waits for the user to have agreed to it. */
void updateCheck(gboolean interactive)
{
	Check* ch;
	GTask* t;

	if (gUpdating)
	{
		/* the daily check is under way: asked for from the menu, it now answers as such */
		if (interactive && gChecking) { gChecking->interactive = TRUE; setStatusText(T(S_UPD_CHECKING)); }
		return;
	}
	if (!interactive && (!gCfg.updatesAsked || !gCfg.checkUpdates || !due(gCfg.lastUpdateCheck))) return;
	gUpdating = TRUE;
	if (interactive) setStatusText(T(S_UPD_CHECKING));
	ch = gChecking = g_new0(Check, 1);
	ch->interactive = interactive;
	t = g_task_new(NULL, NULL, checked, ch);
	g_task_set_task_data(t, ch, NULL);
	g_task_run_in_thread(t, askGitHub);
	g_object_unref(t);
}

/* The Faro started after an update says whether the version it was going to install runs now. */
static void afterUpdate(void)
{
	char* pf = pendingFile();
	char* want = NULL;
	int cmp;

	if (g_file_get_contents(pf, &want, NULL, NULL))
	{
		g_strstrip(want);
		g_unlink(pf);
		if (versionCompare(FARO_VERSION_STR, want, &cmp))
		{
			char* m = cmp >= 0 ? TR(S_UPD_UPDATED, FARO_VERSION_STR) : TR(S_UPD_NOT_INSTALLED, want, FARO_VERSION_STR);
			showMessage(NULL, m);
			g_free(m);
		}
		g_free(want);
	}
	g_free(pf);
}

gboolean updateRelaunch(void)
{
	if (!gRelaunch) return FALSE;
	execl(INSTALLED_PATH, INSTALLED_PATH, (char*)NULL);
	return TRUE;
}

/* Buttons: 0 No, 1 Yes. Closed without an answer, nothing is kept and the question comes back at
 * the next start. */
static void onFirstAnswer(int choice, gpointer data)
{
	(void)data;
	if (choice < 0) return;
	gCfg.checkUpdates = choice == 1;
	gCfg.updatesAsked = 1;
	configSave();
	settingsRefresh();
}

/* The first start asks once whether Faro may look for new versions. */
void askUpdatesOnce(void)
{
	const char* buttons[] = { T(S_FIRST_UPD_NO), T(S_FIRST_UPD_YES), NULL };
	char* text;

	if (gCfg.updatesAsked) return;
	text = g_strdup_printf("%s\n\n%s", T(S_FIRST_UPD_HEAD), T(S_FIRST_UPD_BODY));
	ask(NULL, text, buttons, onFirstAnswer, NULL);
	g_free(text);
}

static void firstCheck(gpointer data)
{
	(void)data;
	updateCheck(FALSE);
}

static gboolean daily(gpointer data)
{
	firstCheck(data);
	return G_SOURCE_CONTINUE;
}

void updateInit(void)
{
	afterUpdate();
	/* a minute after the start, then every hour: updateCheck lets one a day through */
	g_timeout_add_seconds_once(60, firstCheck, NULL);
	g_timeout_add_seconds(3600, daily, NULL);
}
