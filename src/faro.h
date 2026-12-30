/**
  faro.h
  Faro for Linux: how much of your Claude plan is left, on every computer you use.

  Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
  Date: December 14, 2026
  SPDX-License-Identifier: GPL-2.0-only

  What the parts of the program share: the computers it measures and what it learnt about
  them, the settings, and the functions each file offers the others.
**/

#ifndef FARO_H
#define FARO_H

#include <gtk/gtk.h>
#include <string.h>

#include "version.h"
#include "ui_strings.h"

#define APP_ID "io.github.gabriel_castiglia.Faro"   /* the Makefile reads it from here; also the names of the files in data/ */

/* ------------------------------------------------------------------ computers */

#define MAX_SOURCES 16
#define MAX_MODELS  2                   /* weekly limits of one model (Fable, for one) shown per computer */

enum { KIND_LOCAL = 0, KIND_SSH = 1 };
enum { OS_AUTO = 0, OS_WINDOWS = 1, OS_POSIX = 2 };

/* One computer whose Claude account is shown: this one, or another one reached over SSH. */
typedef struct {
	int id;                             /* stable while the program runs, so a late result finds its row */
	char name[64];
	int kind;
	char host[128], user[64], key[1024];
	int port;
	int os;                             /* what the user chose */
	int osFound;                        /* what OS_AUTO found out (OS_AUTO until then) */
} Source;

/* The weekly limit of one model, when the plan has one. */
typedef struct {
	char name[32];
	double pct;
	gint64 reset;
} ModelLimit;

/* The answer of one measurement. A failed one carries errCode and the probe's own words. */
typedef struct {
	int id;
	int ok;
	int osFound;
	int off;                            /* "off":true, numbers kept for a computer that is switched off */
	int noSsh;                          /* "no_ssh":true, off only because ssh has no way to it */
	gint64 measuredAt;                  /* "measured": when the numbers were taken; 0 = just now */
	int reach;                          /* REACH_*: what a failure says of the computer itself */
	int hasS5h, hasWeek;
	double s5h, week;
	gint64 s5hReset, weekReset, loginEnds;
	int nModels;
	ModelLimit model[MAX_MODELS];
	char plan[48];
	int errCode;
	char errText[200];
} ProbeResult;

/* What the last measurements of one computer said. A failed measurement keeps the last good
 * numbers and only records why it failed and when. */
typedef struct {
	int have;                           /* at least one good measurement */
	int busy;                           /* a measurement is running */
	ProbeResult last;                   /* the last good answer */
	int off;                            /* the computer is switched off, as far as can be told */
	int noSsh;                          /* shown as off only because ssh has no way to it */
	int fails;                          /* failed measurements in a row */
	gint64 goodAt, failedAt;
	int errCode;
	char errText[200];
} Usage;

enum { ERR_NONE = 0, ERR_NOLOGIN, ERR_NOCLAUDE, ERR_EXPIRED, ERR_NET, ERR_REPLY, ERR_SSH, ERR_NOSSH,
       ERR_TIMEOUT, ERR_START, ERR_OTHER };

/* Whether a computer that could not be measured is there: it answered something, it is off (it
 * does not answer a ping and the way to it does), the way to it is down, or nothing can be said. */
enum { REACH_UNKNOWN = 0, REACH_ANSWERS, REACH_OFF, REACH_NO_WAY };
#define FAILS_BEFORE_PING 3             /* failures in a row before a computer is pinged */

extern Source gSrc[MAX_SOURCES];
extern Usage gUse[MAX_SOURCES];
extern int gSrcCount;

/* ------------------------------------------------------------------ settings */

enum { THEME_NIGHT = 0, THEME_OCEAN, THEME_PAPER, THEME_SAND, THEME_RETRO_DARK, THEME_RETRO_LIGHT,
       THEME_CONTRAST_BLACK, THEME_CONTRAST_WHITE, THEME_COUNT };
enum { PALETTE_THEME = 0, PALETTE_COUNT = 7 };   /* the colour sets of draw.c: the theme's own, then six */
enum { ICON_NIGHT = 0, ICON_BLUE, ICON_TEAL, ICON_AMBER, ICON_RED, ICON_PURPLE, ICON_COUNT };
extern const char* const ICON_KEYS[ICON_COUNT];

typedef struct {
	int lang, interval, autoStart, onTop, everyScreen, checkUpdates, theme, icon;
	int opacity;                        /* the background's opacity in percent; 0: the theme's own */
	int palette;                        /* the colour set for low, middle and high use; 0: the theme's */
	int x, y;                           /* where the widget was left (X11), INT_MIN = not yet */
	gint64 lastUpdateCheck;
	int updatesAsked;
	GHashTable* screens;                /* where each copy was left: screen key -> "x y" */
	GHashTable* sizes;                  /* the widget's size on each screen: screen key -> percent */
} Config;

extern Config gCfg;
extern char* gConfigDir;
extern GtkWindow* gWidget;
extern gboolean gDemo;                  /* --demo: invented computers, nothing measured or saved */

const char* T(int id);
char* TR(int id, ...);                  /* T(id) used as a printf format; g_free the result */
gint64 now(void);                       /* Unix time */

/* ------------------------------------------------------------------ config.c */

void configLoad(void);
void configSave(void);
void setAutoStart(gboolean on);
int  newSourceId(void);
int  clampOpacity(int percent);         /* 20 to 100, or 0 for the theme's own */
/* g_strlcpy for text: never cut inside a character, so that what is kept is still UTF-8 (which is
 * all that a settings file can be read back as). */
void copyText(char* out, const char* s, gsize cap);

/* ------------------------------------------------------------------ probe.c */

/* Runs argv with `in` on its standard input, in the folder dir (NULL: this program's). Returns its
 * exit status, or -1 when it could not start or was stopped. *out gets the bytes it printed and
 * *err those of its error output (both end in a NUL; g_free them), or why it could not start; with
 * err NULL both streams go to *out, which is NULL when it could not start. */
int runCommand(const char* const* argv, const char* dir, const char* in, char** out, char** err);

/* Measures one computer on a thread of its own; done(result, data) runs on the main loop and
 * owns the result (g_free it). */
typedef void (*ProbeDone)(ProbeResult* r, gpointer data);
void probeStart(const Source* s, int fails, ProbeDone done, gpointer data);   /* fails: failures in a row before this one */
int  parseReach(const char* out);       /* REACH_*, from what the ping script printed */
gboolean sshRoute(const char* config, char** host, char** jumps);   /* from "ssh -G"; both to be freed */
gboolean mayBeOff(const ProbeResult* r);
void usageTake(Usage* u, const ProbeResult* r, gint64 at);
char* usageLine(const Usage* u);        /* the last good answer as a probe's line; NULL when there is none */
void lastSave(void);                    /* the last answers in last.ini, so they are there after a restart */
void lastLoad(void);

/* Measures one computer on this thread, waiting for the answer. */
void    probeMeasure(const Source* s, ProbeResult* r);
int     parseProbeLine(const char* text, ProbeResult* r);
gint64  parseIsoTime(const char* s);
void    planLabel(const char* plan, const char* tier, char* out, int cap);
int     detectOs(const char* unameOutput);
gboolean sshNameValid(const char* name, gboolean allowEmpty);
char*    psCommandLine(const char* script);

/* ------------------------------------------------------------------ ping.c (session pings) */

#define DAY_MIN     1440
#define WINDOW_MIN  300                 /* the 5-hour session of the plan */
#define MAX_PINGS   6
#define MAX_WINDOWS 12                  /* a day holds at most five windows; room to spare */
#define WORKDAYS    0x1F                /* PingPlan.days: Monday to Friday */
#define EVERY_DAY   0x7F

/* When to send a ping: the days (bit 0 Monday ... bit 6 Sunday), the times as minutes of the
 * day, sorted, and the working hours they are meant for. */
typedef struct {
	int enabled;
	int days;
	int n;
	int at[MAX_PINGS];
	int workFrom, workTo;               /* minutes of the day, workFrom < workTo */
} PingPlan;

/* One 5-hour window of a day, in minutes from that day's midnight (the end may pass the next one). */
typedef struct {
	int start, end;
	int ping;                           /* the ping that opens it; -1: the user's own first message */
	int work;                           /* minutes of it inside the working hours */
} PingWindow;

enum { PING_SENT = 0, PING_OPEN, PING_FAILED };

extern PingPlan gPing;
void  pingTidy(PingPlan* p);
int   pingWindows(const PingPlan* p, int withPings, PingWindow* win, int cap, int* opens);
int   pingFreshLimits(const PingPlan* p, int withPings);
/* The next ping after `minute` of `weekday` (0 Monday): its minute of the day, with *inDays
 * how many days ahead (0 today); -1 when none is planned. */
int   pingNext(const PingPlan* p, int weekday, int minute, int* inDays);
/* The badge on the widget: "ping 15:03", "ping Mon 05:00" or "ping off"; g_free the result. */
char* pingBadge(void);
void  pingSuggest(PingPlan* p);
char* pingTimesText(const PingPlan* p);
void  pingParseTimes(PingPlan* p, const char* text);
int   pingApply(void);                  /* the crontab follows gPing; 0 when it was accepted */
void  pingDropRetry(void);              /* takes out the extra ping an open window left, if any */
/* Whether one more ping at `minute` of `weekday` (0 Monday), with no window open then, gives the
 * day that follows more fresh limits in the working hours than the plan alone. */
int   pingRetryHelps(const PingPlan* p, int weekday, int minute);
gboolean pingTaskExists(void);
gboolean pingLastLine(char* when, int whenCap, int* what, char* detail, int detailCap, char* retry, int retryCap);
int   runPing(void);                    /* faro --ping */

/* ------------------------------------------------------------------ ping_ui.c */

void pingWindow(GtkWindow* owner);

/* ------------------------------------------------------------------ layout.c (the windows: their parts, resizing) */

GtkWidget* label(const char* text, gboolean bold, gboolean dim);   /* it wraps, from the left */
void setMargins(GtkWidget* w, int side, int top, int bottom);
/* A window that can be resized from its designed size (its default width, and the height its
 * content needs at that width) up to a third larger, and never past its screen. */
void layoutLimit(GtkWindow* w);
/* The largest size of a window designed at w x h on a screen of sw x sh. */
void layoutLargest(int w, int h, int sw, int sh, int* maxW, int* maxH);

/* ------------------------------------------------------------------ faro.c */

void measureAll(void);
void relayout(void);
void quitFaro(void);
void openSettings(void);
void aboutWindow(GtkWindow* parent);
void setTheme(int theme);
void setOpacity(int percent);
void setPalette(int palette);
void setIconColour(int colour);
void setLanguage(int lang);
void restartTimer(void);
void syncScreens(void);
void resetPosition(void);

/* The size of the widget on each screen, in percent of its normal size; a screen never set is
 * at 100. A screen is known by its key, "x_y_width_height" of its place on the desktop, the same
 * key under which a copy's place is kept. */
#define SCREEN_SIZE_MIN 50
#define SCREEN_SIZE_MAX 250
char* screenKey(const GdkRectangle* g);
int   screenSize(const GdkRectangle* g);
/* Keeps the size for that screen and redraws every widget at once. */
void  setScreenSize(const GdkRectangle* g, int percent);
/* The screen the widget stands on, as its place in the display's list of monitors; -1 if unknown. */
int   widgetScreen(void);
void setStatusText(const char* text);
void formatReset(gint64 t, gboolean weekly, char* out, int cap);
void describeError(int errCode, const char* errText, char* out, int cap);
int  sourceStatus(int i, char* out, int cap);
void showMessage(GtkWindow* parent, const char* text);
/* A question with buttons (last one is the default); answer(index, data) runs when one is pressed,
 * with -1 when the dialog is closed. */
void ask(GtkWindow* parent, const char* text, const char* const* buttons, void (*answer)(int, gpointer), gpointer data);
void openUri(const char* uri);

/* ------------------------------------------------------------------ draw.c */

/* The header buttons run from HIT_REFRESH to HIT_CLOSE; HIT_PINGS is the session pings' badge. */
enum { HIT_NONE = 0, HIT_REFRESH, HIT_SETTINGS, HIT_HIDE, HIT_CLOSE, HIT_PINGS, HIT_COUNT };
extern int gHover;

double widgetHeight(void);              /* in pixels, for the drawing area */
double widgetWidth(void);
void   drawWidget(cairo_t* cr);
int    hitTest(double x, double y);
gboolean drawWidgetToPng(const char* path, double scale);

/* ------------------------------------------------------------------ x11.c */

/* Placing the widget and keeping it above other windows: X11 only (Wayland leaves both to the
 * compositor). */
void x11Place(GtkWindow* w, int x, int y);
gboolean x11Position(GtkWindow* w, int* x, int* y);
void x11KeepAbove(GtkWindow* w, gboolean above);
void x11SkipTaskbar(GtkWindow* w, gboolean skip);
/* The largest size the window manager lets the user give the window, worked out by
 * layoutLargest from the smallest one GTK has already given it, on a screen of sw x sh. */
void x11LargestSize(GtkWindow* w, int sw, int sh);

/* ------------------------------------------------------------------ settings.c */

void settingsWindow(void);
void openPings(void);                   /* Settings, and the Session pings window over it */
void settingsRefresh(void);

/* ------------------------------------------------------------------ net.c and update.c */

typedef struct { char* tag; char* page; GHashTable* assets; } Release;
typedef void (*Progress)(int pct, gpointer data);

void     netSetAgent(void);
GBytes*  netGet(const char* url, GError** error);
gboolean netDownload(const char* url, const char* path, Progress p, gpointer data, GError** error);
Release* releaseParse(const char* json, GError** error);
Release* releaseLatest(const char* repo, GError** error);
const char* releaseAsset(Release* r, const char* name);
void     releaseFree(Release* r);
/* *cmp < 0, 0 or > 0 as version a is older than b, the same or newer; FALSE when either is not a
 * version. */
gboolean versionCompare(const char* a, const char* b, int* cmp);
gboolean versionNewer(const char* tag, const char* mine);

#define RELEASE_ID "faro-linux"         /* this program, in what the author signs */
/* Whether sigBase64 is the signature of exactly these bytes by one of the two release keys. */
gboolean releaseSigned(const guint8* data, gsize len, const char* sigBase64);
/* The same of the line "<id> <version> <sha256>": the program, the version and the SHA-256 of the
 * package in lower-case hexadecimal. */
gboolean packageSigned(const char* id, const char* version, const char* sha256, const char* sigBase64);
char*    debAssetName(const char* version);
void     updateCheck(gboolean interactive);
void     updateInit(void);
void     askUpdatesOnce(void);
gboolean updateRelaunch(void);

/* ------------------------------------------------------------------ selftest.c */

int runSelfTest(void);

#endif
