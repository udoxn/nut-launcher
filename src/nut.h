/* nut-launcher - Spotlight-like launcher for the Xfce panel */
#ifndef NUT_H
#define NUT_H

#include <gtk/gtk.h>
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

/* apps.c ----------------------------------------------------------------- */
void  nut_apps_init    (void);
void  nut_apps_search  (const char *needle, GPtrArray *out);
void  nut_apps_shutdown(void);

/* history.c -------------------------------------------------------------- */
void  nut_history_load  (void);
int   nut_history_boost (const char *key);
void  nut_history_bump  (const char *key);

/* calc.c ----------------------------------------------------------------- */
/* Returns TRUE and sets *out if expr is a complete arithmetic expression. */
gboolean nut_calc_eval   (const char *expr, double *out);
char    *nut_calc_format (double v);

/* files.c ---------------------------------------------------------------- */
void  nut_files_set_enabled (gboolean enabled);
void  nut_files_refresh     (gboolean force);
void  nut_files_search      (const char *needle, GPtrArray *out, int max);
void  nut_files_path_search (const char *query, GPtrArray *out, int max);
void  nut_files_shutdown    (void);
gboolean nut_files_ready    (void);

/* icon.c ----------------------------------------------------------------- */
typedef enum { NUT_ICON_AUTO, NUT_ICON_WHITE, NUT_ICON_BLACK } NutIconColor;
GIcon *nut_icon_new          (const GdkRGBA *color);
GIcon *nut_icon_new_for_mode (NutIconColor mode, GtkWidget *widget); /* AUTO: widget's fg */

/* launcher.c ------------------------------------------------------------- */
typedef struct _NutLauncher NutLauncher;

NutLauncher *nut_launcher_new        (void);
void         nut_launcher_free       (NutLauncher *l);
void         nut_launcher_toggle     (NutLauncher *l);
void         nut_launcher_show       (NutLauncher *l);
void         nut_launcher_hide       (NutLauncher *l);
gboolean     nut_launcher_recently_hidden (NutLauncher *l);
void         nut_launcher_set_web_url (NutLauncher *l, const char *tmpl);
void         nut_launcher_set_text   (NutLauncher *l, const char *text);

G_END_DECLS

#endif
