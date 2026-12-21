/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* nut-launcher - Spotlight-like launcher for the Xfce panel */
#ifndef NUT_H
#define NUT_H

#include <gtk/gtk.h>
#include <glib/gi18n-lib.h>  /* _() uses GETTEXT_PACKAGE, set by the Makefile */
#include <gio/gdesktopappinfo.h>

G_BEGIN_DECLS

typedef enum {
  NUT_KIND_CALC,
  NUT_KIND_APP,
  NUT_KIND_SYS,
  NUT_KIND_URL,
  NUT_KIND_FILE,
  NUT_KIND_DIR,
  NUT_KIND_CMD,
  NUT_KIND_WEB,
  NUT_KIND_WINDOW,
  NUT_KIND_CLIP,
  NUT_KIND_TIMER,
  NUT_KIND_HELP,
  NUT_KIND_EMOJI,
  NUT_KIND_LINK,
} NutKind;

typedef struct {
  NutKind   kind;
  int       score;
  char     *title;
  char     *subtitle;
  GIcon    *icon;
  GAppInfo *app;   /* NUT_KIND_APP */
  char     *data;  /* path, uri, command line or text depending on kind */
} NutResult;

NutResult *nut_result_new  (NutKind kind, int score, const char *title,
                            const char *subtitle, GIcon *icon, const char *data);
void       nut_result_free (gpointer r);

/* match.c ---------------------------------------------------------------- */
/* Casefold + NFKC + katakana->hiragana. Returns newly allocated string. */
char *nut_fold   (const char *s);
/* Score needle against already folded haystack. 0 = no match. */
int   nut_match  (const char *hay, const char *needle, gboolean fuzzy);

/* Something to open in the browser: URL or bare domain. */
gboolean nut_is_url (const char *q);

/* apps.c ----------------------------------------------------------------- */
void  nut_apps_init    (void);
void  nut_apps_search  (const char *needle, GPtrArray *out);
void  nut_apps_shutdown(void);
/* theme icon of the app whose WM_CLASS matches (folded); borrowed or NULL */
void   nut_apps_invalidate     (void);  /* reload names, e.g. after a language change */
GIcon *nut_apps_icon_for_class (const char *f_class, const char *f_instance);

/* windows.c -------------------------------------------------------------- */
void  nut_windows_refresh  (GtkWidget *self);   /* snapshot open windows */
void  nut_windows_search   (const char *needle, GPtrArray *out);
void  nut_windows_activate (const char *xid, guint32 timestamp);
void  nut_windows_clear    (void);

/* clip.c ----------------------------------------------------------------- */
void     nut_clip_init        (void);
void     nut_clip_set_enabled (gboolean enabled);
gboolean nut_clip_enabled     (void);
void     nut_clip_search      (const char *needle, GPtrArray *out, int max);
void     nut_clip_remove      (const char *text);
guint    nut_clip_count       (void);
void     nut_clip_shutdown    (void);

/* history.c -------------------------------------------------------------- */
void  nut_history_load  (void);
int   nut_history_boost (const char *key);
void  nut_history_bump  (const char *key);
GPtrArray *nut_history_top (const char *prefix, int max);

/* emoji.c ---------------------------------------------------------------- */
void  nut_emoji_search   (const char *needle, GPtrArray *out, int max); /* needle folded */
void  nut_emoji_used     (const char *emoji);
void  nut_emoji_shutdown (void);

/* links.c ---------------------------------------------------------------- */
typedef enum { NUT_LINK_URL, NUT_LINK_COMMAND, NUT_LINK_TERMINAL } NutLinkType;
typedef struct {
  char        *keyword;
  char        *name;
  NutLinkType  type;
  char        *target;   /* URL or command line; %s = the words typed */
} NutLink;
NutLink   *nut_link_new          (const char *keyword, const char *name, NutLinkType type, const char *target);
GPtrArray *nut_links_new_array   (void);                 /* frees its NutLinks */
GPtrArray *nut_links_get         (void);                 /* current list, owned */
gboolean   nut_links_save        (GPtrArray *links);
void       nut_links_shutdown    (void);
gboolean   nut_link_keyword_ok   (const char *kw, GPtrArray *others, const char **why);
gboolean   nut_link_takes_words  (const NutLink *k);
char      *nut_link_expand       (const NutLink *k, const char *words);
gboolean   nut_links_query       (const char *input, GPtrArray *out);
void       nut_links_search      (const char *needle, GPtrArray *out);
char      *nut_links_keywords    (void);
void       nut_links_list        (const char *filter, GPtrArray *out);
GtkWidget *nut_links_editor_new  (GtkWindow *parent);   /* linkedit.c */

/* calc.c ----------------------------------------------------------------- */
/* Returns TRUE and sets *out if expr is a complete arithmetic expression. */
gboolean nut_calc_eval   (const char *expr, double *out);
char    *nut_calc_format (double v);

/* cmd.c ------------------------------------------------------------------ */
typedef enum {
  NUT_CMD_NOTIFY,    /* in the background, notify when it fails */
  NUT_CMD_QUIET,     /* in the background, ignore the result */
  NUT_CMD_TERMINAL,
} NutCmdMode;
typedef void (*NutCmdFailed) (const char *cmd, const char *reason, const char *err);
void  nut_cmd_run           (const char *cmd, NutCmdMode mode);
void  nut_cmd_set_failed_cb (NutCmdFailed cb);   /* tests: replaces the notification */
void  nut_cmd_shutdown      (void);

/* files.c ---------------------------------------------------------------- */
void  nut_files_set_enabled (gboolean enabled);
void  nut_files_refresh     (gboolean force);
void  nut_files_search      (const char *needle, GPtrArray *out, int max);
void  nut_files_path_search (const char *query, GPtrArray *out, int max);
void  nut_files_shutdown    (void);
gboolean nut_files_ready    (void);

/* icon.c ----------------------------------------------------------------- */
typedef enum { NUT_ICON_AUTO, NUT_ICON_WHITE, NUT_ICON_BLACK } NutIconColor;
void             nut_icon_color_for_mode (NutIconColor mode, GtkWidget *widget, GdkRGBA *out);
cairo_surface_t *nut_icon_surface        (int size, int scale, const GdkRGBA *color);
GdkPixbuf       *nut_icon_pixbuf         (int size, const GdkRGBA *color);
GdkPixbuf       *nut_gear_pixbuf         (int size, const GdkRGBA *color);
typedef enum { NUT_GLYPH_PAUSE, NUT_GLYPH_PLAY, NUT_GLYPH_CLOSE } NutGlyph;
GdkPixbuf       *nut_glyph_pixbuf        (NutGlyph glyph, int size, const GdkRGBA *color);

/* timerwin.c ------------------------------------------------------------- */
void       nut_timerwin_update   (gpointer unused);   /* pass to nut_timer_init () */
void       nut_timerwin_shutdown (void);
GtkWidget *nut_timerwin_get      (guint n);

/* i18n.c ----------------------------------------------------------------- */
void        nut_i18n_set_language   (const char *lang);   /* "" = follow the system */
char      **nut_i18n_child_environ  (void);               /* g_strfreev () */
void        nut_i18n_prepare_launch (GAppLaunchContext *ctx);
GPtrArray  *nut_i18n_languages      (void);               /* codes, [0] = "" */
const char *nut_i18n_language_name  (const char *code);

/* timer.c ---------------------------------------------------------------- */
typedef void (*NutTimerChanged) (gpointer data);
void     nut_timer_init     (NutTimerChanged cb, gpointer data); /* cb: every second while running */
void     nut_timer_shutdown (void);
gboolean nut_timer_parse    (const char *arg, gint64 *end, gint64 *total, char **label);
guint    nut_timer_start    (gint64 end, gint64 total, const char *label); /* 0: NUT_TIMER_MAX reached */
void     nut_timer_cancel   (guint id);
guint    nut_timer_count    (void);
#define  NUT_TIMER_MAX 5     /* running at the same time */
typedef struct {
  guint    id;               /* increasing: creation order */
  gint64   end;              /* real time; G_MAXINT64 while paused */
  gint64   total;            /* original length */
  gint64   left;             /* remaining time while paused */
  gboolean paused;
  char    *label;            /* NULL: none */
} NutTimer;
GList   *nut_timer_list     (void);   /* NutTimer*, soonest first; owned by timer.c */
gint64   nut_timer_remaining (const NutTimer *t);
gboolean nut_timer_toggle_pause (guint id);
char    *nut_timer_format_remaining (gint64 usec);
void     nut_timer_search   (const char *arg, GPtrArray *out);
gboolean nut_timer_activate (const char *data);

/* launcher.c ------------------------------------------------------------- */
typedef struct _NutLauncher NutLauncher;

NutLauncher *nut_launcher_new        (void);
void         nut_launcher_free       (NutLauncher *l);
void         nut_launcher_toggle     (NutLauncher *l);
void         nut_launcher_show       (NutLauncher *l);
void         nut_launcher_hide       (NutLauncher *l);
void         nut_launcher_set_web_url (NutLauncher *l, const char *tmpl);
void         nut_launcher_set_text   (NutLauncher *l, const char *text);
/* shows a settings button in the entry; NULL hides it */
typedef void (*NutLauncherAction) (gpointer data);
void         nut_launcher_set_settings_cb (NutLauncher *l, NutLauncherAction cb, gpointer data);
/* background opacity, 0.3 .. 1.0 (only visible with a compositor) */
void         nut_launcher_set_opacity (NutLauncher *l, double opacity);
/* colours of the popup: the desktop's GTK theme, or a light / dark one of our own */
typedef enum { NUT_THEME_AUTO, NUT_THEME_LIGHT, NUT_THEME_DARK } NutTheme;
void         nut_launcher_set_theme   (NutLauncher *l, NutTheme theme);
/* the same, for everything we draw (popup and timer windows) */
void         nut_style_init           (void);
void         nut_style_set_opacity    (double opacity);
void         nut_style_set_theme      (NutTheme theme);

G_END_DECLS

#endif
