/**
  net.c
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  What the updates need from the network: the latest release of the GitHub repository, its
  downloads, and the comparison of version numbers. Everything here blocks, so it runs on worker
  threads (GTask), each with a connection of its own. A request carries nothing but
  "Faro/<version>" as the program name.
**/

#include "faro.h"

#include <json-glib/json-glib.h>

#include <libsoup/soup.h>

static char* gAgent;
static GPrivate gSession = G_PRIVATE_INIT(g_object_unref);

void netSetAgent(void)
{
	gAgent = g_strdup_printf("Faro/%s", FARO_VERSION_STR);
}

/* A session of this thread's own: a SoupSession must stay in the thread that made it. */
static SoupSession* session(void)
{
	SoupSession* s = g_private_get(&gSession);
	if (!s)
	{
		s = soup_session_new_with_options("user-agent", gAgent, "timeout", 30, NULL);
		g_private_set(&gSession, s);
	}
	return s;
}

static SoupMessage* request(const char* url, GError** error)
{
	SoupMessage* m = soup_message_new("GET", url);
	if (!m) g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "%s", url);
	else if (strstr(url, "api.github.com")) soup_message_headers_append(soup_message_get_request_headers(m), "Accept", "application/vnd.github+json");
	return m;
}

static gboolean statusOk(SoupMessage* m, GError** error)
{
	guint st = soup_message_get_status(m);
	if (SOUP_STATUS_IS_SUCCESSFUL(st)) return TRUE;
	g_set_error(error, G_IO_ERROR, st == SOUP_STATUS_NOT_FOUND ? G_IO_ERROR_NOT_FOUND : G_IO_ERROR_FAILED,
	            "HTTP %u %s", st, soup_message_get_reason_phrase(m));
	return FALSE;
}

GBytes* netGet(const char* url, GError** error)
{
	SoupMessage* m = request(url, error);
	GBytes* b;

	if (!m) return NULL;
	b = soup_session_send_and_read(session(), m, NULL, error);
	if (b && !statusOk(m, error)) g_clear_pointer(&b, g_bytes_unref);
	g_object_unref(m);
	return b;
}

/* Writes the answer to "path" as it arrives; "p" gets the percentage, or -1 when the size is
 * unknown. A failed download leaves no file behind. */
gboolean netDownload(const char* url, const char* path, Progress p, gpointer data, GError** error)
{
	SoupMessage* m = request(url, error);
	GInputStream* in;
	GFileOutputStream* out = NULL;
	GFile* f = g_file_new_for_path(path);
	gboolean ok = FALSE;

	if (!m) { g_object_unref(f); return FALSE; }
	in = soup_session_send(session(), m, NULL, error);
	if (in && statusOk(m, error) && (out = g_file_replace(f, NULL, FALSE, G_FILE_CREATE_PRIVATE, NULL, error)))
	{
		goffset total = soup_message_headers_get_content_length(soup_message_get_response_headers(m)), done = 0;
		guint8 buf[65536];
		gssize n;
		int last = -2;

		while ((n = g_input_stream_read(in, buf, sizeof buf, NULL, error)) > 0)
		{
			int pct;
			if (!g_output_stream_write_all(G_OUTPUT_STREAM(out), buf, n, NULL, NULL, error)) { n = -1; break; }
			done += n;
			pct = total > 0 ? (int)(done * 100 / total) : -1;
			if (pct != last && p) p(pct, data);
			last = pct;
		}
		ok = n == 0 && g_output_stream_close(G_OUTPUT_STREAM(out), NULL, error);
	}
	if (out) g_object_unref(out);
	if (in) g_object_unref(in);
	if (!ok) g_file_delete(f, NULL, NULL);
	g_object_unref(f);
	g_object_unref(m);
	return ok;
}

/* ------------------------------------------------------------------ releases */

static const char* jstr(JsonObject* o, const char* k)
{
	JsonNode* n = json_object_get_member(o, k);
	return n && JSON_NODE_HOLDS_VALUE(n) && json_node_get_value_type(n) == G_TYPE_STRING ? json_node_get_string(n) : NULL;
}

static gboolean isHttps(const char* url) { return url && g_str_has_prefix(url, "https://"); }

/* The answer of GitHub's "latest release": its tag, its page and its files (name -> address). An
 * address that is not https:// is left out. */
Release* releaseParse(const char* json, GError** error)
{
	JsonParser* p = json_parser_new();
	JsonNode* root;
	JsonObject* o;
	JsonNode* an;
	Release* r = NULL;

	if (json_parser_load_from_data(p, json, -1, error) && (root = json_parser_get_root(p)) && JSON_NODE_HOLDS_OBJECT(root)
	    && jstr(o = json_node_get_object(root), "tag_name"))
	{
		r = g_new0(Release, 1);
		r->tag = g_strdup(jstr(o, "tag_name"));
		r->page = isHttps(jstr(o, "html_url")) ? g_strdup(jstr(o, "html_url")) : NULL;
		r->assets = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
		if ((an = json_object_get_member(o, "assets")) && JSON_NODE_HOLDS_ARRAY(an))
		{
			JsonArray* a = json_node_get_array(an);
			for (guint i = 0; i < json_array_get_length(a); i++)
			{
				JsonNode* x = json_array_get_element(a, i);
				const char *name, *url;
				if (!JSON_NODE_HOLDS_OBJECT(x)) continue;
				name = jstr(json_node_get_object(x), "name");
				url = jstr(json_node_get_object(x), "browser_download_url");
				if (name && *name && isHttps(url)) g_hash_table_insert(r->assets, g_strdup(name), g_strdup(url));
			}
		}
	}
	else if (error && !*error) g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "tag_name");
	g_object_unref(p);
	return r;
}

Release* releaseLatest(const char* repo, GError** error)
{
	char* url = g_strdup_printf("https://api.github.com/repos/%s/releases/latest", repo);
	GBytes* b = netGet(url, error);
	Release* r = NULL;

	g_free(url);
	if (b)
	{
		char* json = g_strndup(g_bytes_get_data(b, NULL), g_bytes_get_size(b));
		r = releaseParse(json, error);
		g_free(json);
		g_bytes_unref(b);
	}
	return r;
}

const char* releaseAsset(Release* r, const char* name)
{
	return g_hash_table_lookup(r->assets, name);
}

void releaseFree(Release* r)
{
	if (!r) return;
	g_free(r->tag);
	g_free(r->page);
	g_hash_table_destroy(r->assets);
	g_free(r);
}

/* An optional v, then two to four numbers of up to nine digits with dots between them; the
 * missing ones are zero, so a version with two numbers equals the same one with a third zero.
 * Faro for Windows reads versions by the same rule. FALSE if the text is not a version. */
static gboolean parseVersion(const char* s, long v[4])
{
	int n = 0;

	memset(v, 0, 4 * sizeof v[0]);
	if (!s) return FALSE;
	if (*s == 'v' || *s == 'V') s++;
	while (n < 4)
	{
		char* end;
		if (!g_ascii_isdigit(*s)) return FALSE;
		v[n++] = strtol(s, &end, 10);
		if (end - s > 9) return FALSE;
		s = end;
		if (*s != '.') break;
		s++;
	}
	return *s == 0 && n >= 2;
}

gboolean versionCompare(const char* a, const char* b, int* cmp)
{
	long x[4], y[4];

	if (!parseVersion(a, x) || !parseVersion(b, y)) return FALSE;
	*cmp = 0;
	for (int i = 0; i < 4 && !*cmp; i++)
		if (x[i] != y[i]) *cmp = x[i] < y[i] ? -1 : 1;
	return TRUE;
}

/* Whether a published tag is newer than the version in use; what is not a version never is. */
gboolean versionNewer(const char* tag, const char* mine)
{
	int cmp;
	return versionCompare(tag, mine, &cmp) && cmp > 0;
}
