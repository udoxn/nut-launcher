/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* The popup search window. */
#include "nut.h"
#include <gdk/gdkx.h>
#include <string.h>

#define MAX_ROWS   9
#define WIN_WIDTH  680
#define ICON_SIZE  32

struct _NutLauncher {
  GtkWidget *win;
  GtkWidget *outer;       /* fixed-height container, frame anchored at top */
  GtkWidget *frame;
  GtkWidget *entry;
  GtkWidget *placeholder;
  GtkWidget *sep;
  GtkWidget *scroll;      /* holds the list; scrolls only for the help */
  GtkWidget *list;
  GtkWidget *footer;      /* key hints for the current mode */
  GPtrArray *results;     /* NutResult, in display order */
  char      *web_tmpl;
  gint64     shown_at;
  gint64     focus_lost_at; /* when losing the focus last closed us */
  gboolean   popup_open;   /* entry's context menu is up (it takes the focus) */
  guint      popup_check;
  gboolean   composing;    /* input method has uncommitted text */
  gboolean   path_mode;
  gboolean   timer_mode;
  gboolean   help_mode;    /* the help scrolls instead of dropping rows */
  const char *hint;        /* footer text for this search, translated; NULL = none */
  guint      timer_tick;   /* live countdown while the timer list is shown */
  int        fixed_h;      /* frame height with MAX_ROWS rows; 0 = not measured */
  int        rows_h;       /* list height with MAX_ROWS rows */
  NutLauncherAction settings_cb;
  gpointer   settings_data;
};

static const char *css =
  "window.nut-launcher { background: transparent; }\n"
  ".nut-frame { border: 1px solid alpha(@theme_fg_color, 0.18);"
  "  border-radius: 12px; padding: 6px; }\n"
  ".nut-frame.flat { border-radius: 0; background-color: @theme_base_color; }\n"
  ".nut-emoji { font-size: 26px; }\n"
  ".nut-placeholder { font-size: 20px; opacity: 0.45; }\n"
  ".nut-entry, .nut-entry:focus { font-size: 20px; min-height: 44px; border: none; box-shadow: none;"
  "  background: transparent; padding: 0 6px; }\n"
  ".nut-entry image.left { margin-right: 10px; }\n" /* gap between the magnifier and the text */
  ".nut-entry image.right { margin-left: 8px; opacity: 0.55; }\n"
  ".nut-entry image.right:hover { opacity: 1; }\n"
  ".nut-timer { padding: 3px 4px 3px 12px; border-radius: 10px; }\n"
  ".nut-timer-time { font-size: 15px; font-weight: bold; font-feature-settings: \"tnum\"; }\n"
  ".nut-timer-label { font-size: 12px; opacity: 0.75; }\n"
  ".nut-timer.paused .nut-timer-time { opacity: 0.45; }\n"
  ".nut-timer button { min-width: 24px; min-height: 24px; padding: 2px; border-radius: 6px; }\n"
  ".nut-list, .nut-list row, .nut-frame scrolledwindow, .nut-frame viewport"
  "  { background: transparent; border: none; }\n"
  ".nut-list row { border-radius: 8px; padding: 4px 8px; }\n"
  ".nut-list row:selected { background-color: @theme_selected_bg_color; }\n"
  ".nut-list row:selected label { color: @theme_selected_fg_color; }\n"
  ".nut-title { font-size: 14px; }\n"
  ".nut-sub { font-size: 11px; opacity: 0.65; }\n"
  ".nut-tag { font-size: 11px; opacity: 0.55; }\n"
  ".nut-footer { font-size: 11px; opacity: 0.6; padding: 2px 8px 0 8px; }\n";

/* ---------------------------------------------------------------- results */

static const char *
kind_label (NutKind k)
{
  switch (k)
    {
    case NUT_KIND_CALC: return _("Calculator");
    case NUT_KIND_APP:  return _("Application");
    case NUT_KIND_SYS:  return _("System");
    case NUT_KIND_URL:  return _("URL");
    case NUT_KIND_FILE: return _("File");
    case NUT_KIND_DIR:  return _("Folder");
    case NUT_KIND_CMD:  return _("Command");
    case NUT_KIND_WEB:  return _("Web");
    case NUT_KIND_WINDOW: return _("Window");
    case NUT_KIND_CLIP: return _("Clipboard");
    case NUT_KIND_TIMER: return _("Timer");
    case NUT_KIND_HELP: return _("Help");
    case NUT_KIND_EMOJI: return _("Emoji");
    case NUT_KIND_LINK: return _("Quick link");
    }
  return "";
}

/* Category weight so that apps rank above files of equal match quality. */
static int
weighted (const NutResult *r)
{
  switch (r->kind)
    {
    case NUT_KIND_CALC: return 100000;
    case NUT_KIND_URL:  return 50000;
    case NUT_KIND_APP:  return r->score;
    case NUT_KIND_SYS:  return r->score * 85 / 100;
    case NUT_KIND_FILE:
    case NUT_KIND_DIR:  return r->score * 70 / 100;
    case NUT_KIND_CMD:  return 40000;
    case NUT_KIND_WEB:  return -1;
    case NUT_KIND_WINDOW: return r->score;
    case NUT_KIND_CLIP: return r->score;
    case NUT_KIND_TIMER: return r->score;
    case NUT_KIND_HELP: return r->score;
    case NUT_KIND_EMOJI: return r->score;
    case NUT_KIND_LINK: return r->score;
    }
  return 0;
}

static int
cmp_results (gconstpointer a, gconstpointer b)
{
  const NutResult *x = *(NutResult **) a, *y = *(NutResult **) b;
  int d = weighted (y) - weighted (x);
  if (d)
    return d;
  return g_utf8_collate (x->title, y->title);
}

typedef struct {
  const char *title;
  const char *keys;   /* folded search keywords (all languages), not translated */
  const char *icon;
  const char *cmd;
} SysAction;

static const SysAction sys_actions[] = {
  { N_("Lock Screen"), "lock screen ろっく ろっくすくりーん", "system-lock-screen", "xflock4" },
  /* the session's own dialog offers suspend too, next to log out, restart… */
  { N_("Log Out / Restart / Shut Down / Suspend…"),
    "logout log out reboot restart shutdown power off poweroff suspend sleep hibernate "
    "ろぐあうと さいきどう しゃっとだうん 再起動 電源 すりーぷ さすぺんど",
    "system-shutdown", "xfce4-session-logout" },
};

static void
search_sys (const char *needle, GPtrArray *out)
{
  if (g_utf8_strlen (needle, -1) < 2)
    return;
  for (guint i = 0; i < G_N_ELEMENTS (sys_actions); i++)
    {
      const SysAction *a = &sys_actions[i];
      const char *title = _(a->title);
      char *ft = nut_fold (title);
      char *fe = nut_fold (a->title); /* English title matches too */
      int s = MAX (MAX (nut_match (ft, needle, FALSE), nut_match (fe, needle, FALSE)),
                   nut_match (a->keys, needle, FALSE));
      g_free (ft);
      g_free (fe);
      if (s < 500)
        continue; /* only confident matches for system actions */
      GIcon *ic = g_themed_icon_new_with_default_fallbacks (a->icon);
      g_ptr_array_add (out, nut_result_new (NUT_KIND_SYS, s, title, NULL, ic, a->cmd));
      g_object_unref (ic);
    }
}

static void
add_web (NutLauncher *l, const char *raw, GPtrArray *out)
{
  char *t = g_strdup_printf (_("Search the web for “%s”"), raw);
  GIcon *ic = g_themed_icon_new_with_default_fallbacks ("web-browser");
  g_ptr_array_add (out, nut_result_new (NUT_KIND_WEB, 0, t, NULL, ic, raw));
  g_object_unref (ic);
  g_free (t);
}

/* "google.com" for the help */
static char *
web_engine (NutLauncher *l)
{
  const char *t = l->web_tmpl && strstr (l->web_tmpl, "%s") ? l->web_tmpl : "https://www.google.com/search?q=%s";
  const char *p = strstr (t, "://");
  p = p ? p + 3 : t;
  if (g_str_has_prefix (p, "www."))
    p += 4;
  return g_strndup (p, strcspn (p, "/?#"));
}

static GPtrArray *
run_search (NutLauncher *l, const char *raw_in)
{
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  char *raw = g_strstrip (g_strdup (raw_in));
  l->path_mode = FALSE;
  l->timer_mode = FALSE;
  l->help_mode = FALSE;
  l->hint = NULL;

  if (!*raw)
    goto done;

  /* > command */
  if (raw[0] == '>')
    {
      const char *cmd = raw + 1;
      while (*cmd == ' ')
        cmd++;
      if (*cmd)
        {
          GIcon *ic = g_themed_icon_new_with_default_fallbacks ("utilities-terminal");
          g_ptr_array_add (res, nut_result_new (NUT_KIND_CMD, 0, cmd,
                                                _("Enter: run / Shift+Enter: run in a terminal"), ic, cmd));
          g_object_unref (ic);
        }
      else
        {
          GIcon *ic = g_themed_icon_new_with_default_fallbacks ("utilities-terminal");
          g_ptr_array_add (res, nut_result_new (NUT_KIND_CMD, 0,
                                                _("Type a command, e.g. >xdg-open . or >make -C ~/src"),
                                                _("Runs in the background; you get a notification if it fails"),
                                                ic, NULL));
          g_object_unref (ic);
        }
      l->hint = _("Enter: run · Shift+Enter: run in a terminal (the window stays open)");
      goto done;
    }

  /* "kw words": a quick link (keywords never clash with the commands below) */
  if (nut_links_query (raw_in, res))
    goto done;

  /* t <time> [label] / timer / タイマー: timers. Checked on the unstripped
   * input because "t " (with the space) is what switches the mode. */
  {
    const char *in = raw_in;
    while (*in == ' ')
      in++;
    const char *arg = NULL;
    if ((in[0] == 't' || in[0] == 'T') && in[1] == ' ')
      arg = in + 2;
    else if (g_ascii_strncasecmp (in, "timer", 5) == 0 && (in[5] == '\0' || in[5] == ' '))
      arg = in + 5;
    else if (g_str_has_prefix (in, "タイマー"))
      arg = in + strlen ("タイマー");
    if (arg)
      {
        l->timer_mode = TRUE;
        nut_timer_search (arg, res);
        goto done;
      }
  }

  /* e <text> / emoji / 絵文字: emoji search */
  {
    const char *in = raw_in;
    while (*in == ' ')
      in++;
    const char *arg = NULL;
    if ((in[0] == 'e' || in[0] == 'E') && in[1] == ' ')
      arg = in + 2;
    else if (g_ascii_strncasecmp (in, "emoji", 5) == 0 && (in[5] == '\0' || in[5] == ' '))
      arg = in + 5;
    else if (g_str_has_prefix (in, "絵文字"))
      arg = in + strlen ("絵文字");
    else if (g_str_has_prefix (in, "えもじ"))
      arg = in + strlen ("えもじ");
    if (arg)
      {
        char *a = g_strstrip (g_strdup (arg));
        char *needle = nut_fold (a);
        nut_emoji_search (needle, res, MAX_ROWS);
        g_free (needle);
        g_free (a);
        goto done;
      }
  }

  /* cb: clipboard history */
  if (g_ascii_strncasecmp (raw, "cb", 2) == 0 && (raw[2] == '\0' || raw[2] == ' '))
    {
      char *needle = nut_fold (g_strstrip (raw + 2));
      nut_clip_search (needle, res, MAX_ROWS);
      g_free (needle);
      l->hint = _("Enter: copy · Shift+Delete: remove from the history · newest first");
      if (res->len == 0)
        {
          GIcon *ic = g_themed_icon_new_with_default_fallbacks ("edit-paste");
          const char *msg = !nut_clip_enabled () ? _("Clipboard history is disabled (enable it in Properties)")
                            : nut_clip_count () ? _("No matching history")
                                                : _("No history yet");
          g_ptr_array_add (res, nut_result_new (NUT_KIND_CLIP, 0, msg, NULL, ic, NULL));
          g_object_unref (ic);
        }
      goto done;
    }

  /* links / リンク: every quick link */
  {
    const char *arg = NULL;
    if (g_ascii_strncasecmp (raw, "links", 5) == 0 && (raw[5] == '\0' || raw[5] == ' '))
      arg = raw + 5;
    else if (g_str_has_prefix (raw, "リンク"))
      arg = raw + strlen ("リンク");
    if (arg)
      {
        nut_links_list (arg, res);
        l->help_mode = TRUE; /* may be long: scroll */
        l->hint = _("Enter: use the link · Type a keyword and the words, e.g. “gh nut-launcher”");
        goto done;
      }
  }

  /* ? / help: command reference, most used first. Enter inserts the
   * command's prefix, which shows its own examples. */
  if ((g_str_equal (raw, "?") && !strstr (raw_in, "? ")) || g_ascii_strcasecmp (raw, "help") == 0 ||
      g_str_equal (raw, "ヘルプ") || g_str_equal (raw, "へるぷ"))
    {
      static const struct { const char *title, *sub, *icon, *insert; } help[] = {
        { N_("search terms  Apps and files"),
          N_("Just type · Lock Screen and Log Out are found too"), "system-search", NULL },
        { N_("window title  Switch windows"),
          N_("Open windows are found by their title · Enter brings one to the front"),
          "preferences-system-windows", NULL },
        { N_("?text  Web search"), NULL /* names the engine */, "web-browser", "? " },
        { N_("keyword text  Quick links"), NULL /* lists the keywords */, "go-jump", "links" },
        { N_("t 5m  Timer"),
          N_("A small countdown window appears at the top right"), "alarm-symbolic", "t " },
        { N_("1+2*3  Calculator"), N_("Enter copies the result"), "accessories-calculator", "=" },
        { N_("cb text  Clipboard history"), N_("Copied texts, newest first"), "edit-paste", "cb " },
        { N_("e text  Emoji"), N_("Find an emoji by name and copy it"), "face-smile", "e " },
        { N_(">command  Run a shell command"),
          N_("In the background, or in a terminal with Shift+Enter"), "utilities-terminal", ">" },
        { N_("~/ or /  Open a file or folder by path"), N_("Tab completes the name"), "folder", "~/" },
        { N_("example.com  Open a website"), N_("Type an address to open it in the browser"),
          "text-html", NULL },
      };
      for (guint i = 0; i < G_N_ELEMENTS (help); i++)
        {
          GIcon *ic = g_themed_icon_new_with_default_fallbacks (help[i].icon);
          char *sub = NULL;
          if (!help[i].sub && help[i].insert && help[i].insert[0] == '?')
            {
              char *engine = web_engine (l);
              /* TRANSLATORS: %s is the search site, e.g. "google.com" */
              sub = g_strdup_printf (_("Searches %s · also the last row of every search"), engine);
              g_free (engine);
            }
          else if (!help[i].sub)
            {
              char *kws = nut_links_keywords ();
              /* TRANSLATORS: %s lists the quick link keywords, e.g. "gh, yt, w" */
              sub = g_strdup_printf (_("%s · Enter lists them"), kws);
              g_free (kws);
            }
          g_ptr_array_add (res, nut_result_new (NUT_KIND_HELP, 0, _(help[i].title),
                                                sub ? sub : _(help[i].sub), ic, help[i].insert));
          g_free (sub);
          g_object_unref (ic);
        }
      l->help_mode = TRUE;
      l->hint = _("↑↓ Tab: select · Enter: show how to use it · Alt+1–9: pick a row · Esc: close");
      goto done;
    }

  /* ? web search */
  if (raw[0] == '?')
    {
      const char *q = raw + 1;
      while (*q == ' ')
        q++;
      if (*q)
        {
          add_web (l, q, res);
          goto done;
        }
      /* "? " with the space: how to search */
      char *engine = web_engine (l);
      char *sub = g_strdup_printf (_("Searches %s · Change the site in Properties"), engine);
      GIcon *ic = g_themed_icon_new_with_default_fallbacks ("web-browser");
      g_ptr_array_add (res, nut_result_new (NUT_KIND_WEB, 0, _("Type what to search for, e.g. “? weather tokyo”"),
                                            sub, ic, NULL));
      g_object_unref (ic);
      g_free (sub);
      g_free (engine);
      goto done;
    }

  /* path */
  if (raw[0] == '/' || raw[0] == '~')
    {
      l->path_mode = TRUE;
      l->hint = _("Tab: complete the name · Enter: open · Ctrl+Enter: open the folder it is in");
      nut_files_path_search (raw, res, MAX_ROWS);
      g_ptr_array_sort (res, cmp_results);
      if (res->len == 0)
        {
          GIcon *ic = g_themed_icon_new_with_default_fallbacks ("folder");
          g_ptr_array_add (res, nut_result_new (NUT_KIND_DIR, 0, _("Nothing here matches"),
                                                _("Type a path, e.g. ~/Documents/ or /etc/"), ic, NULL));
          g_object_unref (ic);
        }
      goto done;
    }

  if (g_str_equal (raw, "="))
    {
      GIcon *ic = g_themed_icon_new_with_default_fallbacks ("accessories-calculator");
      g_ptr_array_add (res, nut_result_new (NUT_KIND_CALC, 0,
                                            _("Examples: 1+2*3 · (4+5)/2 · 2^10 · 17%5 · sqrt(2) · sin(pi/2)"),
                                            _("Just type a calculation · Start with = to force it, e.g. =pi"),
                                            ic, NULL));
      g_object_unref (ic);
      goto done;
    }

  char *needle = nut_fold (raw);

  double v;
  if (nut_calc_eval (needle, &v))
    {
      char *s = nut_calc_format (v);
      char *t = g_strdup_printf ("= %s", s);
      GIcon *ic = g_themed_icon_new_with_default_fallbacks ("accessories-calculator");
      g_ptr_array_add (res, nut_result_new (NUT_KIND_CALC, 0, t, _("Enter: copy to clipboard"), ic, s));
      g_object_unref (ic);
      g_free (t);
      g_free (s);
    }

  if (nut_is_url (raw))
    {
      char *uri = strstr (raw, "://") ? g_strdup (raw) : g_strconcat ("https://", raw, NULL);
      GIcon *ic = g_themed_icon_new_with_default_fallbacks ("web-browser");
      g_ptr_array_add (res, nut_result_new (NUT_KIND_URL, 0, uri, _("Open in browser"), ic, uri));
      g_object_unref (ic);
      g_free (uri);
    }

  nut_apps_search (needle, res);
  nut_links_search (needle, res);
  nut_windows_search (needle, res);
  search_sys (needle, res);
  nut_files_search (needle, res, 6);
  g_free (needle);

  g_ptr_array_sort (res, cmp_results);
  if (res->len > MAX_ROWS - 1)
    g_ptr_array_set_size (res, MAX_ROWS - 1);
  add_web (l, raw, res);

done:
  if (res->len > MAX_ROWS && !l->help_mode) /* many timers */
    g_ptr_array_set_size (res, MAX_ROWS);
  g_free (raw);
  return res;
}

/* ----------------------------------------------------------------- rows */

/* A label that never widens the window: tiny natural width (max-width-chars
 * 1) and hexpand, so it takes whatever the row gives it and wraps there. */
static GtkWidget *
row_label (const char *text, const char *css_class, int lines, PangoEllipsizeMode ell)
{
  GtkWidget *w = gtk_label_new (text);
  GtkLabel *lb = GTK_LABEL (w);
  gtk_label_set_xalign (lb, 0);
  gtk_label_set_max_width_chars (lb, 1);
  gtk_widget_set_hexpand (w, TRUE);
  gtk_label_set_ellipsize (lb, ell);
  if (lines > 1)
    {
      gtk_label_set_line_wrap (lb, TRUE);
      gtk_label_set_line_wrap_mode (lb, PANGO_WRAP_WORD_CHAR);
      gtk_label_set_lines (lb, lines);
    }
  gtk_style_context_add_class (gtk_widget_get_style_context (w), css_class);
  return w;
}

static GtkWidget *
make_row (NutResult *r, int idx)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);

  GtkWidget *img;
  if (r->kind == NUT_KIND_EMOJI)
    {
      /* the emoji itself in place of the icon */
      img = gtk_label_new (r->data ? r->data : "🔍");
      gtk_widget_set_size_request (img, ICON_SIZE, ICON_SIZE);
      gtk_style_context_add_class (gtk_widget_get_style_context (img), "nut-emoji");
    }
  else
    {
      img = r->icon ? gtk_image_new_from_gicon (r->icon, GTK_ICON_SIZE_DND)
                    : gtk_image_new_from_icon_name ("application-x-executable", GTK_ICON_SIZE_DND);
      gtk_image_set_pixel_size (GTK_IMAGE (img), ICON_SIZE);
    }
  gtk_box_pack_start (GTK_BOX (box), img, FALSE, FALSE, 0);

  GtkWidget *vb = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_valign (vb, GTK_ALIGN_CENTER);
  gboolean is_path = r->kind == NUT_KIND_FILE || r->kind == NUT_KIND_DIR;
  int title_lines = r->kind == NUT_KIND_CLIP ? 3 : 2;
  GtkWidget *t = row_label (r->title, "nut-title", title_lines, PANGO_ELLIPSIZE_END);
  gtk_box_pack_start (GTK_BOX (vb), t, FALSE, FALSE, 0);
  if (r->subtitle && *r->subtitle)
    {
      /* paths read best on one line with the middle elided */
      GtkWidget *s = is_path ? row_label (r->subtitle, "nut-sub", 1, PANGO_ELLIPSIZE_MIDDLE)
                             : row_label (r->subtitle, "nut-sub", 2, PANGO_ELLIPSIZE_END);
      gtk_box_pack_start (GTK_BOX (vb), s, FALSE, FALSE, 0);
    }
  gtk_box_pack_start (GTK_BOX (box), vb, TRUE, TRUE, 0);

  char *tag = idx < 9 ? g_strdup_printf ("%s  Alt+%d", kind_label (r->kind), idx + 1)
                      : g_strdup (kind_label (r->kind));
  GtkWidget *k = gtk_label_new (tag);
  g_free (tag);
  gtk_widget_set_valign (k, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (k), "nut-tag");
  gtk_box_pack_end (GTK_BOX (box), k, FALSE, FALSE, 0);

  GtkWidget *row = gtk_list_box_row_new ();
  gtk_container_add (GTK_CONTAINER (row), box);
  gtk_widget_set_size_request (row, -1, ICON_SIZE + 12);
  gtk_widget_show_all (row);
  return row;
}

static gboolean timer_tick (gpointer data);

static gboolean
is_composited (NutLauncher *l)
{
  return gdk_screen_is_composited (gtk_widget_get_screen (l->win));
}

/* The width the rows get: the frame's, less its padding and border. */
static int
list_width (NutLauncher *l)
{
  GtkStyleContext *sc = gtk_widget_get_style_context (l->frame);
  GtkBorder pad, border;
  gtk_style_context_get_padding (sc, gtk_style_context_get_state (sc), &pad);
  gtk_style_context_get_border (sc, gtk_style_context_get_state (sc), &border);
  return MAX (1, WIN_WIDTH - pad.left - pad.right - border.left - border.right);
}

/* Sizes the list's scrolled window to `h`. It cannot be left to size
 * itself: its viewport asks for the rows' height at their narrowest, i.e.
 * with every label wrapped, which is far too tall. */
static void
pin_list (NutLauncher *l, int h, gboolean scrolls)
{
  GtkScrolledWindow *sw = GTK_SCROLLED_WINDOW (l->scroll);
  gtk_scrolled_window_set_policy (sw, GTK_POLICY_NEVER, scrolls ? GTK_POLICY_AUTOMATIC : GTK_POLICY_EXTERNAL);
  gtk_scrolled_window_set_max_content_height (sw, -1); /* min may not exceed max */
  gtk_scrolled_window_set_min_content_height (sw, h);
  gtk_scrolled_window_set_max_content_height (sw, h);
}

static void
refresh (NutLauncher *l)
{
  GPtrArray *res = run_search (l, gtk_entry_get_text (GTK_ENTRY (l->entry)));

  GList *children = gtk_container_get_children (GTK_CONTAINER (l->list));
  for (GList *c = children; c; c = c->next)
    gtk_widget_destroy (c->data);
  g_list_free (children);

  if (l->results)
    g_ptr_array_unref (l->results);
  l->results = res;

  gboolean any = res->len > 0;
  gtk_widget_set_visible (l->sep, any);
  gtk_widget_set_visible (l->scroll, any);
  gtk_label_set_text (GTK_LABEL (l->footer), l->hint ? l->hint : "");
  gtk_widget_set_visible (l->footer, any && l->hint);

  /* With a fixed-size window, drop rows that would not fit (wrapped rows are
   * taller) instead of letting the window grow. The help scrolls instead. */
  int width = list_width (l);
  int room = -1;
  if (l->fixed_h > 0 && !l->help_mode && is_composited (l))
    {
      int rest = 0;
      pin_list (l, 0, FALSE);
      gtk_widget_get_preferred_height_for_width (l->frame, WIN_WIDTH, NULL, &rest);
      room = l->fixed_h - rest;
    }
  for (guint i = 0; i < res->len; i++)
    {
      GtkWidget *row = make_row (res->pdata[i], i);
      gtk_list_box_insert (GTK_LIST_BOX (l->list), row, -1);
      if (room >= 0 && i > 0)
        {
          int h = 0;
          gtk_widget_get_preferred_height_for_width (l->list, width, NULL, &h);
          if (h > room)
            {
              gtk_widget_destroy (row);
              g_ptr_array_set_size (res, i);
              break;
            }
        }
    }
  int list_h = 0;
  gtk_widget_get_preferred_height_for_width (l->list, width, NULL, &list_h);
  if (l->help_mode && l->rows_h > 0 && list_h > l->rows_h)
    pin_list (l, l->rows_h, TRUE);
  else
    pin_list (l, list_h, FALSE);
  gtk_adjustment_set_value (gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (l->scroll)), 0);

  if (any)
    gtk_list_box_select_row (GTK_LIST_BOX (l->list),
                             gtk_list_box_get_row_at_index (GTK_LIST_BOX (l->list), 0));

  if (l->timer_mode && nut_timer_count () > 0 && !l->timer_tick)
    l->timer_tick = g_timeout_add_seconds (1, timer_tick, l);
}

static gboolean
timer_tick (gpointer data)
{
  NutLauncher *l = data;
  if (!l->timer_mode || !gtk_widget_get_visible (l->win) || nut_timer_count () == 0)
    {
      if (l->timer_mode && gtk_widget_get_visible (l->win))
        refresh (l); /* last timer just ended: drop its row */
      l->timer_tick = 0;
      return G_SOURCE_REMOVE;
    }
  GtkListBoxRow *sel = gtk_list_box_get_selected_row (GTK_LIST_BOX (l->list));
  int idx = sel ? gtk_list_box_row_get_index (sel) : 0;
  refresh (l);
  GtkListBoxRow *row = gtk_list_box_get_row_at_index (GTK_LIST_BOX (l->list), idx);
  if (row)
    gtk_list_box_select_row (GTK_LIST_BOX (l->list), row);
  return G_SOURCE_CONTINUE;
}

static int
selected_index (NutLauncher *l)
{
  GtkListBoxRow *r = gtk_list_box_get_selected_row (GTK_LIST_BOX (l->list));
  return r ? gtk_list_box_row_get_index (r) : -1;
}

static void
move_selection (NutLauncher *l, int delta)
{
  if (!l->results || l->results->len == 0)
    return;
  int n = l->results->len;
  int i = selected_index (l);
  i = ((i < 0 ? 0 : i + delta) % n + n) % n;
  GtkListBoxRow *row = gtk_list_box_get_row_at_index (GTK_LIST_BOX (l->list), i);
  gtk_list_box_select_row (GTK_LIST_BOX (l->list), row);

  /* keep it visible when the list scrolls */
  int x = 0, y = 0;
  if (gtk_widget_translate_coordinates (GTK_WIDGET (row), l->list, 0, 0, &x, &y))
    {
      GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (l->scroll));
      gtk_adjustment_clamp_page (adj, y, y + gtk_widget_get_allocated_height (GTK_WIDGET (row)));
    }
}

/* --------------------------------------------------------------- actions */

static GAppLaunchContext *
launch_ctx (NutLauncher *l)
{
  GdkAppLaunchContext *ctx = gdk_display_get_app_launch_context (gtk_widget_get_display (l->win));
  gdk_app_launch_context_set_timestamp (ctx, gtk_get_current_event_time ());
  nut_i18n_prepare_launch (G_APP_LAUNCH_CONTEXT (ctx)); /* user's language, not ours */
  return G_APP_LAUNCH_CONTEXT (ctx);
}

static void
open_uri (NutLauncher *l, const char *uri)
{
  GError *err = NULL;
  GAppLaunchContext *ctx = launch_ctx (l);
  if (!g_app_info_launch_default_for_uri (uri, ctx, &err))
    {
      g_warning ("nut-launcher: cannot open %s: %s", uri, err->message);
      g_error_free (err);
    }
  g_object_unref (ctx);
}

static void
open_path (NutLauncher *l, const char *path)
{
  char *uri = g_filename_to_uri (path, NULL, NULL);
  if (uri)
    open_uri (l, uri);
  g_free (uri);
}

static void
activate (NutLauncher *l, int idx, GdkModifierType mods)
{
  if (!l->results || idx < 0 || (guint) idx >= l->results->len)
    return;
  NutResult *r = l->results->pdata[idx];
  gboolean shift = (mods & GDK_SHIFT_MASK) != 0;
  gboolean ctrl = (mods & GDK_CONTROL_MASK) != 0;

  switch (r->kind)
    {
    case NUT_KIND_APP:
      {
        GError *err = NULL;
        GAppLaunchContext *ctx = launch_ctx (l);
        if (!g_app_info_launch (r->app, NULL, ctx, &err))
          {
            g_warning ("nut-launcher: %s", err->message);
            g_error_free (err);
          }
        g_object_unref (ctx);
        nut_history_bump (r->data);
        break;
      }
    case NUT_KIND_CALC:
      if (!r->data)
        return; /* examples */
      gtk_clipboard_set_text (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD), r->data, -1);
      gtk_clipboard_set_text (gtk_clipboard_get (GDK_SELECTION_PRIMARY), r->data, -1);
      break;
    case NUT_KIND_SYS:
      nut_cmd_run (r->data, NUT_CMD_QUIET);
      break;
    case NUT_KIND_URL:
      open_uri (l, r->data);
      break;
    case NUT_KIND_FILE:
    case NUT_KIND_DIR:
      if (!r->data)
        return; /* nothing found */
      if (ctrl)
        {
          char *dir = g_path_get_dirname (r->data);
          open_path (l, dir);
          g_free (dir);
        }
      else
        open_path (l, r->data);
      break;
    case NUT_KIND_CMD:
      if (!r->data)
        return; /* examples */
      nut_cmd_run (r->data, shift ? NUT_CMD_TERMINAL : NUT_CMD_NOTIFY);
      break;
    case NUT_KIND_WINDOW:
      {
        guint32 ts = gtk_get_current_event_time ();
        if (ts == GDK_CURRENT_TIME)
          ts = gdk_x11_get_server_time (gtk_widget_get_window (l->win));
        nut_launcher_hide (l); /* hide first so focus can move */
        nut_windows_activate (r->data, ts);
        break;
      }
    case NUT_KIND_EMOJI:
      if (!r->data)
        return; /* hint row */
      gtk_clipboard_set_text (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD), r->data, -1);
      nut_emoji_used (r->data);
      break;
    case NUT_KIND_LINK:
      if (!r->data)
        return; /* still needs the words */
      if (g_str_has_prefix (r->data, "ins:"))
        {
          nut_launcher_set_text (l, r->data + 4);
          return;
        }
      {
        /* "<how>:<keyword>\n<url or command>" */
        const char *colon = strchr (r->data, ':'), *nl = strchr (r->data, '\n');
        if (!colon || !nl)
          return;
        char *how = g_strndup (r->data, colon - r->data);
        char *kw = g_strndup (colon + 1, nl - colon - 1);
        char *key = g_strconcat ("link:", kw, NULL);
        nut_history_bump (key); /* often used links rank higher */
        if (g_str_equal (how, "url"))
          open_uri (l, nl + 1);
        else
          nut_cmd_run (nl + 1, g_str_equal (how, "cmd") && !shift ? NUT_CMD_NOTIFY : NUT_CMD_TERMINAL);
        g_free (key);
        g_free (kw);
        g_free (how);
      }
      break;
    case NUT_KIND_HELP:
      if (r->data)
        nut_launcher_set_text (l, r->data); /* try the command right away */
      return;
    case NUT_KIND_TIMER:
      if (!nut_timer_activate (r->data))
        return; /* help row */
      if (g_str_has_prefix (r->data, "cancel:"))
        {
          /* stay open so the updated list is visible */
          refresh (l);
          return;
        }
      break;
    case NUT_KIND_CLIP:
      if (!r->data)
        return; /* informational row */
      gtk_clipboard_set_text (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD), r->data, -1);
      break;
    case NUT_KIND_WEB:
      if (!r->data)
        return; /* how to search */
      {
        char *q = g_uri_escape_string (r->data, NULL, FALSE);
        const char *tmpl = l->web_tmpl && strstr (l->web_tmpl, "%s") ? l->web_tmpl
                           : "https://www.google.com/search?q=%s";
        GString *u = g_string_new (tmpl);
        g_string_replace (u, "%s", q, 1);
        open_uri (l, u->str);
        g_string_free (u, TRUE);
        g_free (q);
        break;
      }
    }
  nut_launcher_hide (l);
}

static void
complete_path (NutLauncher *l)
{
  int i = selected_index (l);
  if (i < 0)
    return;
  NutResult *r = l->results->pdata[i];
  if ((r->kind != NUT_KIND_FILE && r->kind != NUT_KIND_DIR) || !r->data)
    return;
  char *t = g_strconcat (r->data, r->kind == NUT_KIND_DIR ? "/" : "", NULL);
  const char *home = g_get_home_dir ();
  size_t hl = strlen (home);
  const char *cur = gtk_entry_get_text (GTK_ENTRY (l->entry));
  char *show = (cur[0] == '~' && strncmp (t, home, hl) == 0 && t[hl] == '/') ? g_strconcat ("~", t + hl, NULL)
                                                             : g_strdup (t);
  gtk_entry_set_text (GTK_ENTRY (l->entry), show);
  gtk_editable_set_position (GTK_EDITABLE (l->entry), -1);
  g_free (show);
  g_free (t);
}

/* ---------------------------------------------------------------- signals */

static gboolean
on_key (GtkWidget *w, GdkEventKey *ev, NutLauncher *l)
{
  GdkModifierType mods = ev->state & gtk_accelerator_get_default_mod_mask ();
  guint lower = gdk_keyval_to_lower (ev->keyval); /* Caps Lock */

  if (l->composing)
    return FALSE; /* Enter, arrows, Esc… belong to the input method */

  switch (ev->keyval)
    {
    case GDK_KEY_Delete:
    case GDK_KEY_KP_Delete:
      if (mods == GDK_SHIFT_MASK)
        {
          int i = selected_index (l);
          NutResult *r = i >= 0 ? l->results->pdata[i] : NULL;
          if (r && r->kind == NUT_KIND_CLIP && r->data)
            {
              nut_clip_remove (r->data);
              refresh (l);
              if (i > 0)
                move_selection (l, MIN (i, (int) l->results->len - 1));
              return TRUE;
            }
        }
      break;
    case GDK_KEY_Escape:
      nut_launcher_hide (l);
      return TRUE;
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
      move_selection (l, 1);
      return TRUE;
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
      move_selection (l, -1);
      return TRUE;
    case GDK_KEY_Tab:
      if (l->path_mode)
        complete_path (l);
      else
        move_selection (l, 1);
      return TRUE;
    case GDK_KEY_ISO_Left_Tab:
      move_selection (l, -1);
      return TRUE;
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
    case GDK_KEY_ISO_Enter:
      activate (l, selected_index (l), mods);
      return TRUE;
    }

  if (mods == GDK_CONTROL_MASK && (lower == GDK_KEY_n || lower == GDK_KEY_j))
    {
      move_selection (l, 1);
      return TRUE;
    }
  if (mods == GDK_CONTROL_MASK && (lower == GDK_KEY_p || lower == GDK_KEY_k))
    {
      move_selection (l, -1);
      return TRUE;
    }
  if (mods == GDK_MOD1_MASK && ev->keyval >= GDK_KEY_1 && ev->keyval <= GDK_KEY_9)
    {
      activate (l, ev->keyval - GDK_KEY_1, 0);
      return TRUE;
    }
  return FALSE;
}

static void
update_placeholder (NutLauncher *l)
{
  gtk_widget_set_visible (l->placeholder, gtk_entry_get_text_length (GTK_ENTRY (l->entry)) == 0);
}

/* align the placeholder with where the entry draws its text */
static void
on_entry_allocate (GtkWidget *entry, GdkRectangle *a, NutLauncher *l)
{
  GdkRectangle text;
  gtk_entry_get_text_area (GTK_ENTRY (entry), &text);
  if (gtk_widget_get_margin_start (l->placeholder) != text.x)
    gtk_widget_set_margin_start (l->placeholder, text.x);
}

static void
on_changed (GtkEditable *e, NutLauncher *l)
{
  update_placeholder (l);
  refresh (l);
}

static void
on_preedit (GtkEntry *e, const char *preedit, NutLauncher *l)
{
  l->composing = preedit && *preedit;
  gtk_widget_set_visible (l->placeholder,
                          !l->composing && gtk_entry_get_text_length (GTK_ENTRY (l->entry)) == 0);
}

static void
on_row_activated (GtkListBox *box, GtkListBoxRow *row, NutLauncher *l)
{
  GdkModifierType mods = 0;
  gtk_get_current_event_state (&mods);
  activate (l, gtk_list_box_row_get_index (row), mods & gtk_accelerator_get_default_mod_mask ());
}

static void
hide_unfocused (NutLauncher *l)
{
  nut_launcher_hide (l);
  l->focus_lost_at = g_get_monotonic_time ();
}

/* After the context menu closes, focus normally comes back to us. If the
 * user dismissed it by clicking another window, hide like a normal focus-out. */
static gboolean
check_focus_after_popup (gpointer data)
{
  NutLauncher *l = data;
  l->popup_check = 0;
  if (!l->popup_open && gtk_widget_get_visible (l->win) && !gtk_window_is_active (GTK_WINDOW (l->win)))
    hide_unfocused (l);
  return G_SOURCE_REMOVE;
}

static void
on_popup_deactivate (GtkMenuShell *menu, NutLauncher *l)
{
  l->popup_open = FALSE;
  if (!l->popup_check)
    l->popup_check = g_timeout_add (150, check_focus_after_popup, l);
}

/* Right-click menu on the entry: its grab steals keyboard focus from the
 * window, which must not close the launcher. */
static void
on_populate_popup (GtkEntry *entry, GtkWidget *popup, NutLauncher *l)
{
  if (!GTK_IS_MENU (popup))
    return;
  l->popup_open = TRUE;
  g_signal_connect (popup, "deactivate", G_CALLBACK (on_popup_deactivate), l);
}

static gboolean
on_focus_out (GtkWidget *w, GdkEventFocus *ev, NutLauncher *l)
{
  /* also arrives after we hid ourselves; presenting would show us again */
  if (l->popup_open || !gtk_widget_get_visible (l->win))
    return FALSE;

  /* The hotkey daemon may briefly hold focus right after we appear */
  if (g_get_monotonic_time () - l->shown_at < 250 * 1000)
    {
      gtk_window_present_with_time (GTK_WINDOW (l->win),
                                    gdk_x11_get_server_time (gtk_widget_get_window (l->win)));
      return FALSE;
    }
  hide_unfocused (l);
  return FALSE;
}

static gboolean
on_delete (GtkWidget *w, GdkEvent *ev, NutLauncher *l)
{
  nut_launcher_hide (l);
  return TRUE;
}

/* With a compositor the window keeps a constant size (tall enough for all
 * rows) so the entry never moves while results change; the window shape is
 * clipped to the visible frame so the empty part is neither drawn, blurred
 * by the compositor, nor clickable. Without one we fall back to shrink-to-fit. */
static void
measure_fixed_height (NutLauncher *l)
{
  if (l->fixed_h > 0)
    return;
  NutResult *sample = nut_result_new (NUT_KIND_APP, 0, "Sample", "Sample subtitle", NULL, NULL);
  GList *children = gtk_container_get_children (GTK_CONTAINER (l->list));
  gboolean sep_vis = gtk_widget_get_visible (l->sep), list_vis = gtk_widget_get_visible (l->scroll);
  gboolean foot_vis = gtk_widget_get_visible (l->footer);
  char *foot = g_strdup (gtk_label_get_text (GTK_LABEL (l->footer)));
  gtk_widget_show (l->sep);
  gtk_widget_show (l->scroll);
  gtk_widget_show (l->footer); /* room for the key hints below the rows */
  gtk_label_set_text (GTK_LABEL (l->footer), "Sample");
  GtkWidget *rows[MAX_ROWS];
  int have = g_list_length (children);
  for (int i = have; i < MAX_ROWS; i++)
    {
      rows[i] = make_row (sample, i);
      gtk_list_box_insert (GTK_LIST_BOX (l->list), rows[i], -1);
    }
  /* labels wrap, so measure at the real width */
  int width = list_width (l), rows_nat = 0, nat = 0;
  gtk_widget_get_preferred_height_for_width (l->list, width, NULL, &rows_nat);
  pin_list (l, rows_nat, FALSE);
  gtk_widget_get_preferred_height_for_width (l->frame, WIN_WIDTH, NULL, &nat);
  for (int i = have; i < MAX_ROWS; i++)
    gtk_widget_destroy (rows[i]);
  int now = 0;
  gtk_widget_get_preferred_height_for_width (l->list, width, NULL, &now);
  pin_list (l, now, FALSE);
  gtk_widget_set_visible (l->sep, sep_vis);
  gtk_widget_set_visible (l->scroll, list_vis);
  gtk_widget_set_visible (l->footer, foot_vis);
  gtk_label_set_text (GTK_LABEL (l->footer), foot);
  g_free (foot);
  g_list_free (children);
  nut_result_free (sample);
  l->fixed_h = nat;
  l->rows_h = rows_nat;
}

static void
on_frame_allocate (GtkWidget *frame, GdkRectangle *a, NutLauncher *l)
{
  if (!is_composited (l))
    {
      gtk_widget_shape_combine_region (l->win, NULL);
      return;
    }
  cairo_rectangle_int_t r = { a->x, a->y, a->width, a->height };
  cairo_region_t *reg = cairo_region_create_rectangle (&r);
  gtk_widget_shape_combine_region (l->win, reg);
  cairo_region_destroy (reg);
}

static void
update_composited (GdkScreen *screen, NutLauncher *l)
{
  GtkStyleContext *sc = gtk_widget_get_style_context (l->frame);
  if (gdk_screen_is_composited (screen))
    {
      gtk_style_context_remove_class (sc, "flat");
      measure_fixed_height (l);
      gtk_widget_set_size_request (l->outer, -1, l->fixed_h);
    }
  else
    {
      measure_fixed_height (l); /* the help's height */
      gtk_style_context_add_class (sc, "flat");
      gtk_widget_set_size_request (l->outer, -1, -1);
      gtk_widget_shape_combine_region (l->win, NULL);
    }
}

static void
on_icon_press (GtkEntry *e, GtkEntryIconPosition pos, GdkEvent *ev, NutLauncher *l)
{
  guint button = 0;
  if (pos != GTK_ENTRY_ICON_SECONDARY || !l->settings_cb ||
      (gdk_event_get_button (ev, &button) && button != GDK_BUTTON_PRIMARY))
    return;
  nut_launcher_hide (l); /* the dialog takes the focus anyway */
  l->settings_cb (l->settings_data);
}

static void
update_entry_icon (GtkWidget *entry, NutLauncher *l)
{
  GdkRGBA c;
  nut_icon_color_for_mode (NUT_ICON_AUTO, entry, &c);
  GdkPixbuf *pb = nut_icon_pixbuf (20, &c);
  gtk_entry_set_icon_from_pixbuf (GTK_ENTRY (entry), GTK_ENTRY_ICON_PRIMARY, pb);
  g_object_unref (pb);
  if (l->settings_cb)
    {
      pb = nut_gear_pixbuf (18, &c);
      gtk_entry_set_icon_from_pixbuf (GTK_ENTRY (entry), GTK_ENTRY_ICON_SECONDARY, pb);
      g_object_unref (pb);
    }
}

/* ----------------------------------------------------------------- public */

NutLauncher *
nut_launcher_new (void)
{
  NutLauncher *l = g_new0 (NutLauncher, 1);

  nut_style_init ();

  l->win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  GtkWindow *win = GTK_WINDOW (l->win);
  gtk_window_set_title (win, "nut-launcher");
  gtk_window_set_decorated (win, FALSE);
  gtk_window_set_resizable (win, FALSE);
  gtk_window_set_skip_taskbar_hint (win, TRUE);
  gtk_window_set_skip_pager_hint (win, TRUE);
  gtk_window_set_keep_above (win, TRUE);
  gtk_window_set_type_hint (win, GDK_WINDOW_TYPE_HINT_DIALOG);
  gtk_window_stick (win);
  gtk_style_context_add_class (gtk_widget_get_style_context (l->win), "nut-launcher");

  GdkScreen *screen = gtk_widget_get_screen (l->win);
  GdkVisual *rgba = gdk_screen_get_rgba_visual (screen);
  if (rgba)
    {
      gtk_widget_set_visual (l->win, rgba);
      gtk_widget_set_app_paintable (l->win, TRUE);
    }

  l->outer = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_container_add (GTK_CONTAINER (l->win), l->outer);

  GtkWidget *frame = l->frame = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_style_context_add_class (gtk_widget_get_style_context (frame), "nut-frame");
  gtk_widget_set_size_request (frame, WIN_WIDTH, -1);
  gtk_widget_set_valign (frame, GTK_ALIGN_START);
  gtk_box_pack_start (GTK_BOX (l->outer), frame, FALSE, FALSE, 0);

  l->entry = gtk_entry_new ();
  gtk_entry_set_has_frame (GTK_ENTRY (l->entry), FALSE);
  gtk_style_context_add_class (gtk_widget_get_style_context (l->entry), "nut-entry");
  /* GTK3 hides the placeholder while the entry has focus, i.e. always for
   * us, so draw our own on top and show it whenever the entry is empty. */
  GtkWidget *overlay = gtk_overlay_new ();
  gtk_container_add (GTK_CONTAINER (overlay), l->entry);
  l->placeholder = gtk_label_new (_("Search  ( ? for help )"));
  gtk_label_set_xalign (GTK_LABEL (l->placeholder), 0);
  gtk_label_set_ellipsize (GTK_LABEL (l->placeholder), PANGO_ELLIPSIZE_END);
  gtk_widget_set_halign (l->placeholder, GTK_ALIGN_FILL);
  gtk_widget_set_valign (l->placeholder, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (l->placeholder), "nut-placeholder");
  gtk_overlay_add_overlay (GTK_OVERLAY (overlay), l->placeholder);
  gtk_overlay_set_overlay_pass_through (GTK_OVERLAY (overlay), l->placeholder, TRUE);
  g_signal_connect (l->entry, "size-allocate", G_CALLBACK (on_entry_allocate), l);
  gtk_box_pack_start (GTK_BOX (frame), overlay, FALSE, FALSE, 0);

  l->sep = gtk_separator_new (GTK_ORIENTATION_HORIZONTAL);
  gtk_box_pack_start (GTK_BOX (frame), l->sep, FALSE, FALSE, 0);

  l->list = gtk_list_box_new ();
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (l->list), GTK_SELECTION_BROWSE);
  gtk_list_box_set_activate_on_single_click (GTK_LIST_BOX (l->list), TRUE);
  gtk_widget_set_can_focus (l->list, FALSE);
  gtk_style_context_add_class (gtk_widget_get_style_context (l->list), "nut-list");
  l->scroll = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (l->scroll), GTK_POLICY_NEVER, GTK_POLICY_NEVER);
  gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (l->scroll), TRUE);
  gtk_container_add (GTK_CONTAINER (l->scroll), l->list);
  gtk_box_pack_start (GTK_BOX (frame), l->scroll, FALSE, FALSE, 0);

  l->footer = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (l->footer), 0);
  gtk_label_set_ellipsize (GTK_LABEL (l->footer), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (l->footer), 1); /* never widens the window */
  gtk_style_context_add_class (gtk_widget_get_style_context (l->footer), "nut-footer");
  gtk_box_pack_start (GTK_BOX (frame), l->footer, FALSE, FALSE, 0);

  g_signal_connect (l->entry, "changed", G_CALLBACK (on_changed), l);
  g_signal_connect (l->entry, "preedit-changed", G_CALLBACK (on_preedit), l);
  g_signal_connect (l->entry, "populate-popup", G_CALLBACK (on_populate_popup), l);
  g_signal_connect (l->win, "key-press-event", G_CALLBACK (on_key), l);
  g_signal_connect (l->win, "focus-out-event", G_CALLBACK (on_focus_out), l);
  g_signal_connect (l->win, "delete-event", G_CALLBACK (on_delete), l);
  g_signal_connect (l->list, "row-activated", G_CALLBACK (on_row_activated), l);
  g_signal_connect (screen, "composited-changed", G_CALLBACK (update_composited), l);
  g_signal_connect (frame, "size-allocate", G_CALLBACK (on_frame_allocate), l);
  g_signal_connect (l->entry, "style-updated", G_CALLBACK (update_entry_icon), l);
  g_signal_connect (l->entry, "icon-press", G_CALLBACK (on_icon_press), l);


  gtk_widget_show_all (l->outer);
  update_entry_icon (l->entry, l);
  gtk_widget_hide (l->sep);
  gtk_widget_hide (l->scroll);
  gtk_widget_hide (l->footer);
  update_composited (screen, l);

  nut_history_load ();
  nut_apps_init ();
  return l;
}

void
nut_launcher_free (NutLauncher *l)
{
  if (!l)
    return;
  if (l->timer_tick)
    g_source_remove (l->timer_tick);
  if (l->popup_check)
    g_source_remove (l->popup_check);
  g_signal_handlers_disconnect_by_data (gtk_widget_get_screen (l->win), l);
  gtk_widget_destroy (l->win);
  if (l->results)
    g_ptr_array_unref (l->results);
  g_free (l->web_tmpl);
  g_free (l);
}

/* Our own light and dark colours. Only the popup uses them: switching GTK
 * to a dark variant would also restyle the panel button, and many themes
 * (Arc-Lighter, Greybird…) ship no dark variant at all. */
static const struct {
  const char *bg, *fg, *border, *sep, *hover;
} palettes[] = {
  [NUT_THEME_LIGHT] = { "250,250,251", "#1f1f22", "rgba(0,0,0,0.16)", "rgba(0,0,0,0.10)", "rgba(0,0,0,0.05)" },
  [NUT_THEME_DARK] = { "40,40,44", "#e9e9ec", "rgba(255,255,255,0.14)", "rgba(255,255,255,0.10)", "rgba(255,255,255,0.06)" },
};
#define SELECTED_BG "#3d7bd9"

/* Shared by the popup and the timer windows, which use the same classes. */
static GtkCssProvider *style_css;  /* opacity and theme colours */
static double style_opacity = 0.95;
static NutTheme style_theme = NUT_THEME_AUTO;

static void
update_css (void)
{
  if (!style_css)
    return;
  char op[G_ASCII_DTOSTR_BUF_SIZE];
  g_ascii_formatd (op, sizeof op, "%.2f", style_opacity);
  char *css;
  if (style_theme == NUT_THEME_LIGHT || style_theme == NUT_THEME_DARK)
    {
      const typeof (palettes[0]) *p = &palettes[style_theme];
      css = g_strdup_printf (
        ".nut-frame { background-color: rgba(%s,%s); border-color: %s; }\n"
        ".nut-frame.flat { background-color: rgb(%s); }\n"
        ".nut-frame label, .nut-entry, .nut-frame button { color: %s; caret-color: %s; }\n"
        ".nut-frame button:hover { background-image: none; background-color: %s; border-color: transparent;"
        " box-shadow: none; }\n"
        ".nut-entry selection { background-color: " SELECTED_BG "; color: #ffffff; }\n"
        ".nut-frame separator { background-color: %s; }\n"
        ".nut-list row:hover { background-color: %s; }\n"
        ".nut-list row:selected { background-color: " SELECTED_BG "; }\n"
        ".nut-list row:selected label { color: #ffffff; }\n",
        p->bg, op, p->border, p->bg, p->fg, p->fg, p->hover, p->sep, p->hover);
    }
  else /* .nut-frame.flat (no compositor) is more specific and stays opaque */
    css = g_strdup_printf (".nut-frame { background-color: alpha(@theme_base_color, %s); }", op);
  gtk_css_provider_load_from_data (style_css, css, -1, NULL);
  g_free (css);
}

/* Loads the styles once per process; the launcher can be recreated. */
void
nut_style_init (void)
{
  if (style_css)
    return;
  GdkScreen *screen = gdk_screen_get_default ();
  GtkCssProvider *p = gtk_css_provider_new ();
  gtk_css_provider_load_from_data (p, css, -1, NULL);
  gtk_style_context_add_provider_for_screen (screen, GTK_STYLE_PROVIDER (p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref (p);
  style_css = gtk_css_provider_new (); /* added later: wins over the base styles */
  gtk_style_context_add_provider_for_screen (screen, GTK_STYLE_PROVIDER (style_css),
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  update_css ();
}

void
nut_style_set_opacity (double opacity)
{
  style_opacity = CLAMP (opacity, 0.3, 1.0);
  update_css ();
}

void
nut_style_set_theme (NutTheme theme)
{
  style_theme = CLAMP (theme, NUT_THEME_AUTO, NUT_THEME_DARK);
  update_css ();
}

void
nut_launcher_set_opacity (NutLauncher *l, double opacity)
{
  nut_style_set_opacity (opacity);
}

void
nut_launcher_set_theme (NutLauncher *l, NutTheme theme)
{
  nut_style_set_theme (theme);
}

void
nut_launcher_set_web_url (NutLauncher *l, const char *tmpl)
{
  g_free (l->web_tmpl);
  l->web_tmpl = g_strdup (tmpl);
}

static void
place (NutLauncher *l)
{
  GdkDisplay *disp = gtk_widget_get_display (l->win);
  GdkSeat *seat = gdk_display_get_default_seat (disp);
  int px = 0, py = 0;
  gdk_device_get_position (gdk_seat_get_pointer (seat), NULL, &px, &py);
  GdkMonitor *mon = gdk_display_get_monitor_at_point (disp, px, py);
  GdkRectangle wa;
  gdk_monitor_get_workarea (mon, &wa);

  int w = 0, h = 0;
  gtk_widget_get_preferred_width (l->win, NULL, &w);
  gtk_widget_get_preferred_height (l->win, NULL, &h);
  int y = wa.y + wa.height * 22 / 100;
  y = MAX (wa.y, MIN (y, wa.y + wa.height - h));
  gtk_window_move (GTK_WINDOW (l->win), wa.x + (wa.width - w) / 2, y);
}

void
nut_launcher_show (NutLauncher *l)
{
  if (gtk_widget_get_visible (l->win))
    {
      gtk_window_present_with_time (GTK_WINDOW (l->win),
                                    gdk_x11_get_server_time (gtk_widget_get_window (l->win)));
      return;
    }
  nut_apps_init ();       /* rebuilds only if .desktop files changed */
  nut_files_refresh (FALSE);
  nut_windows_refresh (l->win);

  /* always start from an empty box (placeholder visible, no results).
   * set_text only emits "changed" if there was text, so refresh anyway. */
  l->composing = FALSE;
  gtk_entry_set_text (GTK_ENTRY (l->entry), "");
  refresh (l);
  place (l);
  gtk_widget_realize (l->win);
  l->shown_at = g_get_monotonic_time ();
  gtk_widget_show (l->win);
  gtk_window_present_with_time (GTK_WINDOW (l->win),
                                gdk_x11_get_server_time (gtk_widget_get_window (l->win)));
  gtk_widget_grab_focus (l->entry);
}

void
nut_launcher_hide (NutLauncher *l)
{
  if (!gtk_widget_get_visible (l->win))
    return;
  gtk_widget_hide (l->win);
  nut_windows_clear ();
}

/* Pressing the hotkey or the panel button takes the focus away first, which
 * already closes the popup; the request that follows must not reopen it. */
void
nut_launcher_toggle (NutLauncher *l)
{
  if (gtk_widget_get_visible (l->win))
    nut_launcher_hide (l);
  else if (!l->focus_lost_at || g_get_monotonic_time () - l->focus_lost_at > 500 * 1000)
    nut_launcher_show (l);
}

void
nut_launcher_set_settings_cb (NutLauncher *l, NutLauncherAction cb, gpointer data)
{
  l->settings_cb = cb;
  l->settings_data = data;
  if (cb)
    {
      update_entry_icon (l->entry, l);
      gtk_entry_set_icon_tooltip_text (GTK_ENTRY (l->entry), GTK_ENTRY_ICON_SECONDARY, _("Properties"));
    }
  else
    gtk_entry_set_icon_from_pixbuf (GTK_ENTRY (l->entry), GTK_ENTRY_ICON_SECONDARY, NULL);
}

void
nut_launcher_set_text (NutLauncher *l, const char *text)
{
  gtk_entry_set_text (GTK_ENTRY (l->entry), text);
  gtk_editable_set_position (GTK_EDITABLE (l->entry), -1);
}
