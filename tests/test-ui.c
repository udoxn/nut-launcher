/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Tests of the popup, clipboard history and window switching. They take over
 * the clipboard and focus, so they only run through tests/run-ui.sh. */
#include "nut.h"
#include <gdk/gdkx.h>
#include <glib/gstdio.h>
#include <string.h>
#include <X11/Xatom.h>

static NutLauncher *l;
static GtkWidget *win, *entry, *list;

static void
spin (int ms)
{
  gint64 end = g_get_monotonic_time () + ms * 1000;
  while (g_get_monotonic_time () < end)
    if (!g_main_context_iteration (NULL, FALSE))
      g_usleep (1000);
}

#define WAIT_FOR(cond)                                   \
  G_STMT_START {                                         \
    for (int i_ = 0; i_ < 300 && !(cond); i_++)          \
      spin (10);                                         \
    g_assert_true (cond);                                \
  } G_STMT_END

static void
find_widgets (GtkWidget *w, gpointer u)
{
  if (GTK_IS_ENTRY (w))
    entry = w;
  else if (GTK_IS_LIST_BOX (w))
    list = w;
  else if (GTK_IS_CONTAINER (w))
    gtk_container_forall (GTK_CONTAINER (w), find_widgets, NULL);
}

static void
launcher_new (void)
{
  l = nut_launcher_new ();
  GList *tops = gtk_window_list_toplevels ();
  win = NULL;
  for (GList *i = tops; i; i = i->next)
    if (g_strcmp0 (gtk_window_get_title (i->data), "nut-launcher") == 0)
      win = i->data;
  g_list_free (tops);
  g_assert_nonnull (win);
  find_widgets (win, NULL);
}

static void
open_popup (void)
{
  if (!gtk_widget_get_visible (win))
    nut_launcher_show (l);
  WAIT_FOR (gtk_window_is_active (GTK_WINDOW (win)));
}

static void
key_press (guint keyval, GdkModifierType mods)
{
  GdkEvent *ev = gdk_event_new (GDK_KEY_PRESS);
  ev->key.window = g_object_ref (gtk_widget_get_window (win));
  ev->key.keyval = keyval;
  ev->key.state = mods;
  ev->key.time = GDK_CURRENT_TIME;
  gdk_event_set_device (ev, gdk_seat_get_keyboard (gdk_display_get_default_seat (gdk_display_get_default ())));
  gtk_main_do_event (ev);
  gdk_event_free (ev);
}

static int
n_rows (void)
{
  GList *c = gtk_container_get_children (GTK_CONTAINER (list));
  int n = g_list_length (c);
  g_list_free (c);
  return n;
}

static int
selected (void)
{
  GtkListBoxRow *r = gtk_list_box_get_selected_row (GTK_LIST_BOX (list));
  return r ? gtk_list_box_row_get_index (r) : -1;
}

static void
collect_labels (GtkWidget *w, gpointer s)
{
  if (GTK_IS_LABEL (w))
    g_string_append_printf (s, "%s\n", gtk_label_get_text (GTK_LABEL (w)));
  else if (GTK_IS_CONTAINER (w))
    gtk_container_forall (GTK_CONTAINER (w), collect_labels, s);
}

static gboolean
row_has (int idx, const char *text)
{
  GtkListBoxRow *r = gtk_list_box_get_row_at_index (GTK_LIST_BOX (list), idx);
  if (!r)
    return FALSE;
  GString *s = g_string_new (NULL);
  collect_labels (GTK_WIDGET (r), s);
  gboolean ok = strstr (s->str, text) != NULL;
  g_string_free (s, TRUE);
  return ok;
}

static const char *
entry_text (void)
{
  return gtk_entry_get_text (GTK_ENTRY (entry));
}

static char *
clipboard_text (void)
{
  return gtk_clipboard_wait_for_text (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD));
}

/* ---------------------------------------------------------------- popup */

static void
test_open_close (void)
{
  open_popup ();
  nut_launcher_set_text (l, "1+1");
  g_assert_true (row_has (0, "= 2"));
  key_press (GDK_KEY_Escape, 0);
  g_assert_false (gtk_widget_get_visible (win));
  open_popup ();
  g_assert_cmpstr (entry_text (), ==, ""); /* starts empty */
  g_assert_cmpint (n_rows (), ==, 0);
  nut_launcher_toggle (l);
  g_assert_false (gtk_widget_get_visible (win));
  for (int i = 0; i < 30; i++)
    nut_launcher_toggle (l);
  spin (50);
  g_assert_false (gtk_widget_get_visible (win));
}

static void
test_focus_out (void)
{
  open_popup ();
  spin (300); /* past the grace period */
  GtkWidget *other = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title (GTK_WINDOW (other), "other");
  gtk_widget_show (other);
  gtk_window_present_with_time (GTK_WINDOW (other), gdk_x11_get_server_time (gtk_widget_get_window (other)));
  WAIT_FOR (!gtk_widget_get_visible (win));
  /* the hotkey itself took the focus: its request must not reopen the popup */
  nut_launcher_toggle (l);
  g_assert_false (gtk_widget_get_visible (win));
  spin (600);
  nut_launcher_toggle (l);
  g_assert_true (gtk_widget_get_visible (win));
  nut_launcher_toggle (l);
  nut_launcher_toggle (l); /* closed on purpose: opens right away */
  g_assert_true (gtk_widget_get_visible (win));
  nut_launcher_hide (l);
  gtk_widget_destroy (other);
  spin (100);
}

static void
test_keys (void)
{
  open_popup ();
  nut_launcher_set_text (l, "?");
  int n = n_rows ();
  g_assert_cmpint (n, >=, 8);
  g_assert_cmpint (selected (), ==, 0);
  key_press (GDK_KEY_Down, 0);
  key_press (GDK_KEY_Tab, 0);
  key_press (GDK_KEY_n, GDK_CONTROL_MASK);
  key_press (GDK_KEY_N, GDK_CONTROL_MASK | GDK_LOCK_MASK); /* Caps Lock */
  g_assert_cmpint (selected (), ==, 4);
  key_press (GDK_KEY_p, GDK_CONTROL_MASK);
  key_press (GDK_KEY_ISO_Left_Tab, GDK_SHIFT_MASK);
  key_press (GDK_KEY_Up, 0);
  key_press (GDK_KEY_Up, 0);
  g_assert_cmpint (selected (), ==, 0);
  key_press (GDK_KEY_Up, 0); /* wraps */
  g_assert_cmpint (selected (), ==, n - 1);
  key_press (GDK_KEY_2, GDK_MOD1_MASK); /* window switching: no prefix */
  g_assert_cmpstr (entry_text (), ==, "?");
  key_press (GDK_KEY_5, GDK_MOD1_MASK); /* inserts the timer prefix */
  g_assert_cmpstr (entry_text (), ==, "t ");
  g_assert_true (gtk_widget_get_visible (win));
  nut_launcher_set_text (l, "t 5m");
  key_press (GDK_KEY_9, GDK_MOD1_MASK); /* no such row */
  g_assert_true (gtk_widget_get_visible (win));
  nut_launcher_hide (l);
  key_press (GDK_KEY_Return, 0); /* harmless while hidden */
}

static GtkWidget *
footer (void)
{
  GList *labels = NULL;
  GList *stack = g_list_prepend (NULL, win);
  GtkWidget *found = NULL;
  while (stack)
    {
      GtkWidget *w = stack->data;
      stack = g_list_delete_link (stack, stack);
      if (GTK_IS_LABEL (w) && gtk_style_context_has_class (gtk_widget_get_style_context (w), "nut-footer"))
        found = w;
      else if (GTK_IS_CONTAINER (w))
        {
          GList *c = gtk_container_get_children (GTK_CONTAINER (w));
          stack = g_list_concat (c, stack);
        }
    }
  g_list_free (labels);
  g_assert_nonnull (found);
  return found;
}

static gboolean
footer_shows (const char *text)
{
  GtkWidget *f = footer ();
  return gtk_widget_get_visible (f) && strstr (gtk_label_get_text (GTK_LABEL (f)), text);
}

/* The help: one row per feature, most used first; it scrolls past nine
 * rows; Enter shows the feature's own examples, which do nothing on Enter. */
static void
test_help (void)
{
  open_popup ();
  nut_launcher_set_text (l, "?");
  int n = n_rows ();
  g_assert_cmpint (n, >, 9); /* nothing dropped */
  g_assert_true (row_has (0, "Apps and files"));
  g_assert_true (row_has (0, "Alt+1"));
  g_assert_false (row_has (9, "Alt+"));
  g_assert_true (footer_shows ("Esc"));
  for (int i = 0; i < n; i++) /* the key hints left the list */
    g_assert_false (row_has (i, "Esc"));

  /* the help is as tall as nine rows and scrolls to the selection */
  GtkWidget *sw = gtk_widget_get_ancestor (list, GTK_TYPE_SCROLLED_WINDOW);
  GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (sw));
  spin (100);
  g_assert_cmpfloat (gtk_adjustment_get_upper (adj), >, gtk_adjustment_get_page_size (adj));
  g_assert_cmpfloat (gtk_adjustment_get_value (adj), ==, 0);
  key_press (GDK_KEY_Up, 0); /* wraps to the last row */
  spin (50);
  g_assert_cmpint (selected (), ==, n - 1);
  g_assert_cmpfloat (gtk_adjustment_get_value (adj) + gtk_adjustment_get_page_size (adj), >=,
                     gtk_adjustment_get_upper (adj) - 1);
  key_press (GDK_KEY_Down, 0);
  spin (50);
  g_assert_cmpfloat (gtk_adjustment_get_value (adj), ==, 0);

  /* every row with a prefix leads to rows that explain it */
  static const struct { const char *row, *text, *footer; } go[] = {
    { "Web search", "Type what to search for", NULL },
    { "Quick links", "gh words", "Enter: use the link" },
    { "Timer", "Examples: t 5m", NULL },
    { "Calculator", "Examples: 1+2*3", NULL },
    { "Clipboard history", "", "Shift+Delete" },
    { "Emoji", "", NULL },
    { "shell command", "Type a command", "Shift+Enter" },
    { "by path", "", "Tab: complete" },
  };
  GPtrArray *a = nut_links_new_array ();
  g_ptr_array_add (a, nut_link_new ("gh", "GitHub", NUT_LINK_URL, "https://github.com/search?q=%s"));
  g_assert_true (nut_links_save (a));
  g_ptr_array_unref (a);
  for (guint k = 0; k < G_N_ELEMENTS (go); k++)
    {
      nut_launcher_set_text (l, "?");
      int row = -1;
      for (int i = 0; i < n_rows () && row < 0; i++)
        if (row_has (i, go[k].row))
          row = i;
      g_assert_cmpint (row, >=, 0);
      while (selected () != row)
        key_press (GDK_KEY_Down, 0);
      key_press (GDK_KEY_Return, 0);
      g_assert_true (gtk_widget_get_visible (win));
      g_assert_cmpstr (entry_text (), !=, "?");
      if (n_rows () < 1)
        g_error ("%s: no rows for “%s”", go[k].row, entry_text ());
      g_assert_true (row_has (0, go[k].text));
      if (go[k].footer)
        g_assert_true (footer_shows (go[k].footer));
      if (*go[k].text)
        {
          key_press (GDK_KEY_Return, 0); /* an example row: stays */
          g_assert_true (gtk_widget_get_visible (win));
        }
    }

  /* ordinary results have no key hints and do not scroll */
  nut_launcher_set_text (l, "zzzz qqqq");
  spin (100);
  g_assert_false (gtk_widget_get_visible (footer ()));
  g_assert_cmpfloat (gtk_adjustment_get_upper (adj), <=, gtk_adjustment_get_page_size (adj));
  /* no empty space below the rows */
  g_assert_cmpint (gtk_widget_get_allocated_height (sw), <=, gtk_widget_get_allocated_height (list) + 1);
  nut_launcher_set_text (l, "links");
  spin (100);
  g_assert_cmpint (gtk_widget_get_allocated_height (sw), <=, gtk_widget_get_allocated_height (list) + 1);
  nut_launcher_set_text (l, "");
  g_assert_false (gtk_widget_get_visible (footer ()));
  nut_launcher_hide (l);
}

/* Enter, arrows and Esc belong to the input method while it is composing. */
static void
test_composing (void)
{
  open_popup ();
  nut_launcher_set_text (l, "1+1");
  g_signal_emit_by_name (entry, "preedit-changed", "すし");
  key_press (GDK_KEY_Return, 0);
  key_press (GDK_KEY_Escape, 0);
  g_assert_true (gtk_widget_get_visible (win));
  g_signal_emit_by_name (entry, "preedit-changed", "");
  key_press (GDK_KEY_Return, 0);
  g_assert_false (gtk_widget_get_visible (win));
}

/* Suspend lives in the session's log-out dialog: one row for all of it. */
static void
test_system_actions (void)
{
  const char *queries[] = { "suspend", "sleep", "さすぺんど", "サスペンド", "shutdown", "logout", "再起動" };
  open_popup ();
  for (guint i = 0; i < G_N_ELEMENTS (queries); i++)
    {
      nut_launcher_set_text (l, queries[i]);
      int found = 0;
      for (int r = 0; r < n_rows (); r++)
        found += row_has (r, "Log Out / Restart / Shut Down / Suspend");
      if (found != 1)
        g_error ("\"%s\": %d log-out rows", queries[i], found);
    }
  nut_launcher_set_text (l, "lock");
  g_assert_true (row_has (0, "Lock Screen"));
  nut_launcher_hide (l);
}

static void
test_copy_results (void)
{
  open_popup ();
  nut_launcher_set_text (l, "6*7");
  key_press (GDK_KEY_Return, 0);
  g_assert_false (gtk_widget_get_visible (win));
  char *s = clipboard_text ();
  g_assert_cmpstr (s, ==, "42");
  g_free (s);
}

static void
test_path_completion (void)
{
  const char *home = g_get_home_dir ();
  char *d = g_build_filename (home, "Docs", "inner", NULL), *sib = g_strconcat (home, "2", NULL);
  g_mkdir_with_parents (d, 0755);
  g_mkdir_with_parents (sib, 0755);
  open_popup ();
  nut_launcher_set_text (l, "~/Do");
  key_press (GDK_KEY_Tab, 0);
  g_assert_cmpstr (entry_text (), ==, "~/Docs/");
  key_press (GDK_KEY_Tab, 0);
  g_assert_cmpstr (entry_text (), ==, "~/Docs/inner/");

  /* a sibling whose name starts like the home folder is not "~" */
  nut_launcher_set_text (l, "~");
  char *base = g_path_get_basename (sib);
  for (int i = 0; i < n_rows () && !row_has (selected (), base); i++)
    key_press (GDK_KEY_Down, 0);
  g_assert_true (row_has (selected (), base));
  key_press (GDK_KEY_Tab, 0);
  g_assert_cmpstr (entry_text (), !=, "~2/");
  g_assert_true (g_str_has_prefix (entry_text (), sib));
  nut_launcher_hide (l);
  g_rmdir (sib);
  g_free (base);
  g_free (sib);
  g_free (d);
}

/* Broken file names crashed the sorting of results. */
static void
test_broken_names (void)
{
  const char *names[] = { "ab\xe3\xe3", "ab\x80\x81", "ab\xff\xfe" }; /* equal scores: sorted by name */
  for (guint i = 0; i < G_N_ELEMENTS (names); i++)
    {
      char *p = g_build_filename (g_get_home_dir (), names[i], NULL);
      g_assert_true (g_file_set_contents (p, "", 0, NULL));
      g_free (p);
    }
  open_popup ();
  nut_launcher_set_text (l, "~/ab");
  g_assert_cmpint (n_rows (), ==, 3);
  key_press (GDK_KEY_Tab, 0);
  nut_launcher_hide (l);
}

/* Anything typed must neither crash nor grow the window. */
static void
test_random_input (void)
{
  static const char *parts[] = {
    "t ", "e ", "cb ", "?", ">", "/", "~", "=", " ", "1", "+", "(", "fire", "絵文字", "タイマー", "help",
    "あ", "漢字", "🔥", ".com", "http://", "%s", "<b>", "&", "\t", "5m", "15:30", "ｶﾞ", "\u202e", "\u0301",
    "links", "リンク", "? ",
  };
  open_popup ();
  nut_launcher_set_text (l, "");
  spin (50);
  int w0, h0, w, h;
  gtk_window_get_size (GTK_WINDOW (win), &w0, &h0);
  gboolean fixed = gdk_screen_is_composited (gtk_widget_get_screen (win));
  char *longtext = g_strnfill (3000, 'W');
  for (int i = 0; i < 300; i++)
    {
      GString *s = g_string_new (i % 50 == 0 ? longtext : "");
      for (int k = g_test_rand_int_range (1, 7); k > 0; k--)
        g_string_append (s, parts[g_test_rand_int_range (0, G_N_ELEMENTS (parts))]);
      nut_launcher_set_text (l, s->str);
      if (n_rows () > 9) /* only the lists that scroll */
        g_assert_true (row_has (0, "Apps and files") || row_has (0, "Quick link"));
      key_press (GDK_KEY_Down, 0);
      if (i % 10 == 0)
        {
          spin (20);
          gtk_window_get_size (GTK_WINDOW (win), &w, &h);
          if (w != w0 || (fixed && h != h0))
            g_error ("window grew to %dx%d (from %dx%d) for: %.80s", w, h, w0, h0, s->str);
        }
      g_string_free (s, TRUE);
    }
  g_free (longtext);
  nut_launcher_hide (l);
}

static void
test_timer_rows (void)
{
  nut_timer_init (NULL, NULL);
  for (int i = 0; i < NUT_TIMER_MAX; i++)
    g_assert_true (nut_timer_activate ("new:1h many"));
  open_popup ();
  nut_launcher_set_text (l, "t 5m");
  g_assert_cmpint (n_rows (), ==, 1 + NUT_TIMER_MAX);
  g_assert_true (row_has (0, "5")); /* "up to 5 timers" */
  key_press (GDK_KEY_Return, 0); /* nothing to start: stays open */
  g_assert_true (gtk_widget_get_visible (win));
  g_assert_cmpuint (nut_timer_count (), ==, NUT_TIMER_MAX);
  key_press (GDK_KEY_Down, 0);
  spin (2200); /* live countdown keeps the selection */
  g_assert_cmpint (selected (), ==, 1);
  key_press (GDK_KEY_Return, 0);
  g_assert_cmpuint (nut_timer_count (), ==, NUT_TIMER_MAX - 1);
  g_assert_true (gtk_widget_get_visible (win));
  nut_launcher_hide (l);
  spin (1100); /* the countdown stops with the popup */
  while (nut_timer_list ())
    nut_timer_cancel (((NutTimer *) nut_timer_list ()->data)->id);
  nut_timer_shutdown ();
}

static void
find_buttons (GtkWidget *w, gpointer list)
{
  if (GTK_IS_BUTTON (w))
    *(GList **) list = g_list_append (*(GList **) list, w);
  else if (GTK_IS_CONTAINER (w))
    gtk_container_forall (GTK_CONTAINER (w), find_buttons, list);
}

static GtkWidget *
timer_button (guint n, int which) /* 0 pause, 1 delete */
{
  GList *b = NULL;
  find_buttons (nut_timerwin_get (n), &b);
  g_assert_cmpuint (g_list_length (b), ==, 2);
  GtkWidget *found = NULL;
  for (GList *i = b; i; i = i->next) /* told apart by tooltip, not by order */
    if ((g_strcmp0 (gtk_widget_get_tooltip_text (i->data), "Delete") == 0) == (which == 1))
      found = i->data;
  g_list_free (b);
  g_assert_nonnull (found);
  return found;
}

static gboolean
window_text_has (GtkWidget *w, const char *text)
{
  GString *s = g_string_new (NULL);
  collect_labels (w, s);
  gboolean ok = strstr (s->str, text) != NULL;
  g_string_free (s, TRUE);
  return ok;
}

/* One window per timer, at the top right, stacked downwards. */
static void
test_timer_windows (void)
{
  nut_timer_init (nut_timerwin_update, NULL);
  nut_timerwin_update (NULL);
  g_assert_null (nut_timerwin_get (0));

  g_assert_true (nut_timer_activate ("new:10m first"));
  g_assert_true (nut_timer_activate ("new:2m second"));
  g_assert_true (nut_timer_activate ("new:1h"));
  spin (300);
  GdkRectangle wa;
  gdk_monitor_get_workarea (gdk_display_get_primary_monitor (gdk_display_get_default ())
                            ? gdk_display_get_primary_monitor (gdk_display_get_default ())
                            : gdk_display_get_monitor (gdk_display_get_default (), 0), &wa);
  int prev_y = -1, x0 = -1;
  for (guint i = 0; i < 3; i++)
    {
      GtkWidget *w = nut_timerwin_get (i);
      g_assert_nonnull (w);
      g_assert_true (gtk_widget_get_visible (w));
      g_assert_false (gtk_window_get_accept_focus (GTK_WINDOW (w)));
      int x, y, width, height;
      gtk_window_get_position (GTK_WINDOW (w), &x, &y);
      gtk_window_get_size (GTK_WINDOW (w), &width, &height);
      g_assert_cmpint (width, <=, 300);  /* small */
      g_assert_cmpint (height, <=, 50);
      g_assert_cmpint (x + width, >, wa.x + wa.width - 40); /* right edge */
      if (x0 >= 0)
        g_assert_cmpint (x, ==, x0);
      g_assert_cmpint (y, >, prev_y);    /* below the previous one */
      x0 = x;
      prev_y = y + height - 1;
    }
  g_assert_null (nut_timerwin_get (3));
  /* creation order, not end time */
  g_assert_true (window_text_has (nut_timerwin_get (0), "first"));
  g_assert_true (window_text_has (nut_timerwin_get (1), "second"));
  g_assert_true (window_text_has (nut_timerwin_get (2), "Timer"));
  g_assert_true (window_text_has (nut_timerwin_get (1), "2:00") || window_text_has (nut_timerwin_get (1), "1:59"));

  /* pause and resume from the window */
  gtk_button_clicked (GTK_BUTTON (timer_button (1, 0)));
  NutTimer *second = g_list_last (nut_timer_list ())->data;
  g_assert_cmpstr (second->label, ==, "second");
  g_assert_true (second->paused);
  spin (1200);
  char *frozen = nut_timer_format_remaining (nut_timer_remaining (second));
  g_assert_true (window_text_has (nut_timerwin_get (1), frozen));
  g_free (frozen);
  gtk_button_clicked (GTK_BUTTON (timer_button (1, 0)));
  g_assert_false (second->paused);

  /* delete the middle one: the others close the gap */
  int y_last_before;
  gtk_window_get_position (GTK_WINDOW (nut_timerwin_get (2)), NULL, &y_last_before);
  gtk_button_clicked (GTK_BUTTON (timer_button (1, 1)));
  g_assert_cmpuint (nut_timer_count (), ==, 2);
  spin (200);
  g_assert_true (window_text_has (nut_timerwin_get (1), "Timer"));
  int y_now;
  gtk_window_get_position (GTK_WINDOW (nut_timerwin_get (1)), NULL, &y_now);
  g_assert_cmpint (y_now, <, y_last_before);
  g_assert_null (nut_timerwin_get (2));

  /* an expired timer's window goes away by itself */
  g_assert_true (nut_timer_activate ("new:1s quick"));
  spin (100);
  g_assert_nonnull (nut_timerwin_get (2));
  for (int i = 0; i < 400 && nut_timerwin_get (2); i++)
    spin (10);
  g_assert_null (nut_timerwin_get (2));

  /* the popup keeps the keyboard while timer windows come and go */
  open_popup ();
  g_assert_true (nut_timer_activate ("new:3m while typing"));
  spin (300);
  g_assert_true (gtk_window_is_active (GTK_WINDOW (win)));
  nut_launcher_hide (l);

  /* recreated windows (language change) */
  nut_timerwin_shutdown ();
  g_assert_null (nut_timerwin_get (0));
  nut_timerwin_update (NULL);
  g_assert_nonnull (nut_timerwin_get (2));

  while (nut_timer_list ())
    nut_timer_cancel (((NutTimer *) nut_timer_list ()->data)->id);
  g_assert_null (nut_timerwin_get (0));
  nut_timerwin_shutdown ();
  nut_timer_shutdown ();
}

static void
test_recreate (void)
{
  for (int i = 0; i < 5; i++) /* as after a language change */
    {
      nut_launcher_show (l);
      nut_launcher_set_text (l, "?");
      nut_launcher_free (l);
      launcher_new ();
      spin (20);
    }
  nut_launcher_free (NULL);
}

/* ------------------------------------------------------------- clipboard */

enum { INFO_TEXT, INFO_HINT };

static void
offer_secret (GtkClipboard *cb, GtkSelectionData *sel, guint info, gpointer text)
{
  if (info == INFO_HINT)
    gtk_selection_data_set (sel, gtk_selection_data_get_target (sel), 8, (const guchar *) "secret", 6);
  else
    gtk_selection_data_set_text (sel, text, -1);
}

static GPtrArray *
clips (const char *needle)
{
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  nut_clip_search (needle, res, 9);
  return res;
}

static void
copy (const char *text)
{
  gtk_clipboard_set_text (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD), text, -1);
  spin (40);
}

static void
test_clipboard (void)
{
  GtkClipboard *cb = gtk_clipboard_get (GDK_SELECTION_CLIPBOARD);
  nut_clip_set_enabled (FALSE);
  nut_clip_set_enabled (TRUE);
  nut_clip_init ();
  copy ("first");
  WAIT_FOR (nut_clip_count () == 1);
  copy ("second\n  line");
  copy ("first"); /* moves to the front, no duplicate */
  copy ("  \n\t ");
  g_assert_cmpuint (nut_clip_count (), ==, 2);
  GPtrArray *res = clips ("");
  g_assert_cmpstr (((NutResult *) res->pdata[0])->data, ==, "first");
  g_assert_cmpstr (((NutResult *) res->pdata[1])->title, ==, "second line");
  g_assert_cmpstr (((NutResult *) res->pdata[1])->data, ==, "second\n  line");
  g_ptr_array_unref (res);

  /* a password, and the same text offered again without the hint */
  GtkTargetEntry t[] = { { (char *) "UTF8_STRING", 0, INFO_TEXT }, { (char *) "x-kde-passwordManagerHint", 0, INFO_HINT } };
  gtk_clipboard_set_with_data (cb, t, 2, offer_secret, NULL, (gpointer) "hunter2");
  spin (80);
  copy ("hunter2");
  res = clips ("hunter");
  g_assert_cmpuint (res->len, ==, 0);
  g_ptr_array_unref (res);

  /* limits */
  char *huge = g_strnfill (600 * 1024, 'x');
  copy (huge);
  g_free (huge);
  g_assert_cmpuint (nut_clip_count (), ==, 2);
  for (int i = 0; i < 210; i++)
    {
      char b[16];
      g_snprintf (b, sizeof b, "item %d", i);
      gtk_clipboard_set_text (cb, b, -1);
      spin (8);
    }
  spin (50);
  g_assert_cmpuint (nut_clip_count (), <=, 200);
  g_assert_cmpuint (nut_clip_count (), >, 150);

  /* through the popup: search, copy, delete */
  open_popup ();
  nut_launcher_set_text (l, "cb item 209");
  g_assert_cmpint (n_rows (), ==, 1);
  key_press (GDK_KEY_Delete, GDK_SHIFT_MASK);
  g_assert_true (row_has (0, "No matching history"));
  key_press (GDK_KEY_Delete, GDK_SHIFT_MASK); /* nothing left to delete */
  key_press (GDK_KEY_Return, 0);
  g_assert_true (gtk_widget_get_visible (win));
  nut_launcher_set_text (l, "cb ITEM 205");
  key_press (GDK_KEY_Return, 0);
  char *s = clipboard_text ();
  g_assert_cmpstr (s, ==, "item 205");
  g_free (s);

  nut_clip_set_enabled (FALSE);
  g_assert_cmpuint (nut_clip_count (), ==, 0);
  copy ("while disabled");
  g_assert_cmpuint (nut_clip_count (), ==, 0);
  nut_clip_set_enabled (TRUE);
  nut_clip_shutdown ();
}

/* --------------------------------------------------------------- windows */

static int desktop_requests, active_requests;

static GdkFilterReturn
root_filter (GdkXEvent *xev, GdkEvent *ev, gpointer u)
{
  XEvent *x = xev;
  if (x->type == ClientMessage)
    {
      if (x->xclient.message_type == gdk_x11_get_xatom_by_name ("_NET_CURRENT_DESKTOP"))
        desktop_requests++;
      if (x->xclient.message_type == gdk_x11_get_xatom_by_name ("_NET_ACTIVE_WINDOW"))
        active_requests++;
    }
  return GDK_FILTER_CONTINUE;
}

static GtkWidget *
new_window (const char *title)
{
  GtkWidget *w = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title (GTK_WINDOW (w), title);
  gtk_window_set_default_size (GTK_WINDOW (w), 200, 100);
  gtk_widget_show (w);
  spin (150);
  return w;
}

static NutResult *
find_window (GPtrArray *res, const char *needle)
{
  g_ptr_array_set_size (res, 0);
  nut_windows_refresh (NULL);
  nut_windows_search (needle, res);
  return res->len ? res->pdata[0] : NULL;
}

static void
test_windows (void)
{
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  GtkWidget *a = new_window ("Alpha 文書"), *b = new_window ("Beta");
  GtkWidget *sticky = new_window ("Sticky");
  gtk_window_stick (GTK_WINDOW (sticky));
  GtkWidget *skip = new_window ("Skipped");
  gtk_window_set_skip_taskbar_hint (GTK_WINDOW (skip), TRUE);
  gtk_window_present (GTK_WINDOW (b));
  spin (200);

  g_assert_nonnull (find_window (res, "文書"));
  g_assert_cmpuint (res->len, ==, 1);
  g_assert_nonnull (strstr (((NutResult *) res->pdata[0])->subtitle, "Workspace 1"));
  g_assert_null (find_window (res, "skipped"));
  g_assert_nonnull (find_window (res, "sticky"));
  g_assert_null (strstr (((NutResult *) res->pdata[0])->subtitle, "Workspace"));

  GdkWindow *root = gdk_get_default_root_window ();
  gdk_window_set_events (root, gdk_window_get_events (root) | GDK_SUBSTRUCTURE_MASK);
  gdk_window_add_filter (NULL, root_filter, NULL);

  NutResult *r = find_window (res, "alpha");
  nut_windows_activate (r->data, gdk_x11_get_server_time (gtk_widget_get_window (a)));
  WAIT_FOR (gtk_window_is_active (GTK_WINDOW (a)));
  g_assert_cmpint (active_requests, ==, 1);
  g_assert_cmpint (desktop_requests, ==, 1);

  /* a window on all workspaces: no workspace change is requested */
  r = find_window (res, "sticky");
  nut_windows_activate (r->data, gdk_x11_get_server_time (gtk_widget_get_window (a)));
  WAIT_FOR (gtk_window_is_active (GTK_WINDOW (sticky)));
  g_assert_cmpint (active_requests, ==, 2);
  g_assert_cmpint (desktop_requests, ==, 1);

  /* minimized windows come back */
  gtk_window_iconify (GTK_WINDOW (a));
  spin (200);
  r = find_window (res, "alpha");
  g_assert_nonnull (r);
  nut_windows_activate (r->data, gdk_x11_get_server_time (gtk_widget_get_window (sticky)));
  WAIT_FOR (gtk_window_is_active (GTK_WINDOW (a)));

  /* the window closes between listing and choosing it */
  r = find_window (res, "beta");
  gtk_widget_destroy (b);
  spin (100);
  nut_windows_activate (r->data, GDK_CURRENT_TIME);
  nut_windows_activate ("0", GDK_CURRENT_TIME);
  nut_windows_activate ("junk", GDK_CURRENT_TIME);
  spin (50);

  /* broken or hostile icon data */
  Display *dpy = GDK_DISPLAY_XDISPLAY (gdk_display_get_default ());
  Atom icon = gdk_x11_get_xatom_by_name ("_NET_WM_ICON");
  static const long bad[][4] = { { 16, 16, 1, 2 }, { -1, 5, 0, 0 }, { 0, 0, 0, 0 }, { 1, 1, 0x80ff0000, 7 }, { 100000, 100000, 1, 1 } };
  for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
      XChangeProperty (dpy, GDK_WINDOW_XID (gtk_widget_get_window (a)), icon, XA_CARDINAL, 32, PropModeReplace,
                       (const unsigned char *) bad[i], 4);
      r = find_window (res, "alpha");
      g_assert_nonnull (r);
      g_assert_nonnull (r->icon);
    }
  /* and a title that is not UTF-8 */
  XChangeProperty (dpy, GDK_WINDOW_XID (gtk_widget_get_window (a)), gdk_x11_get_xatom_by_name ("_NET_WM_NAME"),
                   gdk_x11_get_xatom_by_name ("UTF8_STRING"), 8, PropModeReplace, (const guchar *) "zz\x83\xff", 4);
  r = find_window (res, "zz");
  g_assert_nonnull (r);
  g_assert_true (g_utf8_validate (r->title, -1, NULL));

  gdk_window_remove_filter (NULL, root_filter, NULL);
  nut_windows_clear ();
  g_ptr_array_unref (res);
  gtk_widget_destroy (a);
  gtk_widget_destroy (sticky);
  gtk_widget_destroy (skip);
}

/* ----------------------------------------------------------- quick links */

static void
test_links_launcher (void)
{
  char *out = g_build_filename (g_get_home_dir (), "link-out", NULL);
  GPtrArray *a = nut_links_new_array ();
  g_ptr_array_add (a, nut_link_new ("gh", "GitHub", NUT_LINK_URL, "https://github.com/search?q=%s"));
  char *cmd = g_strdup_printf ("printf %%s %%s > '%s'", out);
  g_ptr_array_add (a, nut_link_new ("mk", "Make a file", NUT_LINK_COMMAND, cmd));
  g_free (cmd);
  g_assert_true (nut_links_save (a));
  g_ptr_array_unref (a);

  open_popup ();
  nut_launcher_set_text (l, "gh nut launcher");
  g_assert_cmpint (n_rows (), ==, 1);
  g_assert_true (row_has (0, "nut launcher"));
  g_assert_true (row_has (0, "https://github.com/search?q=nut%20launcher"));

  nut_launcher_set_text (l, "gh ");
  key_press (GDK_KEY_Return, 0); /* words missing: nothing happens */
  g_assert_true (gtk_widget_get_visible (win));

  /* the words reach the command as one argument */
  nut_launcher_set_text (l, "mk a b; echo bad");
  key_press (GDK_KEY_Return, 0);
  g_assert_false (gtk_widget_get_visible (win));
  char *s = NULL;
  for (int i = 0; i < 200 && !s; i++)
    {
      spin (10);
      g_file_get_contents (out, &s, NULL, NULL);
    }
  g_assert_cmpstr (s, ==, "a b; echo bad");
  g_free (s);

  /* found by name: Enter puts the keyword in the box */
  open_popup ();
  nut_launcher_set_text (l, "github");
  int row = -1;
  for (int i = 0; i < n_rows () && row < 0; i++)
    if (row_has (i, "Quick link"))
      row = i;
  g_assert_cmpint (row, >=, 0);
  while (selected () != row)
    key_press (GDK_KEY_Down, 0);
  key_press (GDK_KEY_Return, 0);
  g_assert_cmpstr (entry_text (), ==, "gh ");
  g_assert_true (gtk_widget_get_visible (win));

  /* the help lists the keywords */
  nut_launcher_set_text (l, "?");
  gboolean listed = FALSE;
  for (int i = 0; i < n_rows (); i++)
    listed |= row_has (i, "gh, mk");
  g_assert_true (listed);

  /* "links" lists them; Enter puts the keyword into the box */
  nut_launcher_set_text (l, "links");
  g_assert_cmpint (n_rows (), ==, 2);
  g_assert_true (row_has (0, "gh words  GitHub"));
  g_assert_true (row_has (1, "mk words  Make a file"));
  nut_launcher_set_text (l, "links make");
  g_assert_cmpint (n_rows (), ==, 1);
  key_press (GDK_KEY_Return, 0);
  g_assert_cmpstr (entry_text (), ==, "mk ");
  nut_launcher_set_text (l, "links zzz");
  g_assert_true (row_has (0, "No matching quick link"));
  key_press (GDK_KEY_Return, 0);
  g_assert_true (gtk_widget_get_visible (win));
  nut_launcher_hide (l);
  g_free (out);
}

static GtkCellRenderer *
column_renderer (GtkTreeView *v, int col)
{
  GList *cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (gtk_tree_view_get_column (v, col)));
  GtkCellRenderer *r = cells->data;
  g_list_free (cells);
  return r;
}

static GList *
widgets_of (GtkWidget *top, GType type)
{
  GList *found = NULL;
  GList *stack = g_list_prepend (NULL, top);
  while (stack)
    {
      GtkWidget *w = stack->data;
      stack = g_list_delete_link (stack, stack);
      if (G_TYPE_CHECK_INSTANCE_TYPE (w, type))
        found = g_list_append (found, w);
      if (GTK_IS_CONTAINER (w))
        {
          GList *c = gtk_container_get_children (GTK_CONTAINER (w));
          stack = g_list_concat (c, stack);
        }
    }
  return found;
}

static GtkWidget *
button_labelled (GtkWidget *top, const char *label)
{
  GList *b = widgets_of (top, GTK_TYPE_BUTTON);
  GtkWidget *found = NULL;
  for (GList *i = b; i; i = i->next)
    if (g_strcmp0 (gtk_button_get_label (i->data), label) == 0)
      found = i->data;
  g_list_free (b);
  g_assert_nonnull (found);
  return found;
}

static void
test_links_editor (void)
{
  GPtrArray *a = nut_links_new_array ();
  g_ptr_array_add (a, nut_link_new ("gh", "GitHub", NUT_LINK_URL, "https://github.com/search?q=%s"));
  g_assert_true (nut_links_save (a));
  g_ptr_array_unref (a);

  GtkWidget *d = nut_links_editor_new (NULL);
  gtk_widget_show (d);
  GList *views = widgets_of (d, GTK_TYPE_TREE_VIEW);
  GtkTreeView *v = views->data;
  g_list_free (views);
  GtkTreeModel *m = gtk_tree_view_get_model (v);
  g_assert_cmpint (gtk_tree_model_iter_n_children (m, NULL), ==, 1);

  /* add a row, then fill it in */
  gtk_button_clicked (GTK_BUTTON (button_labelled (d, "_Add")));
  g_assert_cmpint (gtk_tree_model_iter_n_children (m, NULL), ==, 2);
  g_signal_emit_by_name (column_renderer (v, 0), "edited", "1", "t");   /* built-in */
  g_signal_emit_by_name (column_renderer (v, 0), "edited", "1", "GH");  /* duplicate */
  g_signal_emit_by_name (column_renderer (v, 0), "edited", "1", "a b"); /* space */
  g_assert_cmpuint (nut_links_get ()->len, ==, 1);
  g_signal_emit_by_name (column_renderer (v, 0), "edited", "1", "dd");
  g_signal_emit_by_name (column_renderer (v, 3), "edited", "1", "https://duckduckgo.com/?q=%s");
  g_assert_cmpuint (nut_links_get ()->len, ==, 2);
  NutLink *k = nut_links_get ()->pdata[1];
  g_assert_cmpstr (k->keyword, ==, "dd");
  g_assert_cmpstr (k->name, ==, "dd"); /* name filled in from the keyword */
  g_signal_emit_by_name (column_renderer (v, 1), "edited", "1", "DuckDuckGo");
  g_assert_cmpstr (((NutLink *) nut_links_get ()->pdata[1])->name, ==, "DuckDuckGo");

  /* type: command */
  GtkTreeModel *types;
  g_object_get (column_renderer (v, 2), "model", &types, NULL);
  GtkTreeIter it;
  gtk_tree_model_iter_nth_child (types, &it, NULL, NUT_LINK_COMMAND);
  g_signal_emit_by_name (column_renderer (v, 2), "changed", "1", &it);
  g_object_unref (types);
  g_assert_cmpint (((NutLink *) nut_links_get ()->pdata[1])->type, ==, NUT_LINK_COMMAND);

  /* remove the first one */
  GtkTreePath *p = gtk_tree_path_new_from_string ("0");
  gtk_tree_selection_select_path (gtk_tree_view_get_selection (v), p);
  gtk_tree_path_free (p);
  gtk_button_clicked (GTK_BUTTON (button_labelled (d, "_Remove")));
  g_assert_cmpuint (nut_links_get ()->len, ==, 1);
  g_assert_cmpstr (((NutLink *) nut_links_get ()->pdata[0])->keyword, ==, "dd");
  gtk_button_clicked (GTK_BUTTON (button_labelled (d, "_Remove"))); /* nothing selected */
  gtk_widget_destroy (d);
  spin (50);
}

static int settings_opened;

static void
on_settings (gpointer data)
{
  settings_opened++;
  g_assert_true (data == &settings_opened);
}

static void
press_icon (GtkEntryIconPosition pos, guint button)
{
  GdkEvent *ev = gdk_event_new (GDK_BUTTON_PRESS);
  ev->button.button = button;
  ev->button.window = g_object_ref (gtk_widget_get_window (entry));
  g_signal_emit_by_name (entry, "icon-press", pos, ev);
  gdk_event_free (ev);
}

static void
test_settings_button (void)
{
  g_assert_cmpint (gtk_entry_get_icon_storage_type (GTK_ENTRY (entry), GTK_ENTRY_ICON_SECONDARY), ==, GTK_IMAGE_EMPTY);
  nut_launcher_set_settings_cb (l, on_settings, &settings_opened);
  g_assert_cmpint (gtk_entry_get_icon_storage_type (GTK_ENTRY (entry), GTK_ENTRY_ICON_SECONDARY), ==, GTK_IMAGE_PIXBUF);
  open_popup ();
  press_icon (GTK_ENTRY_ICON_PRIMARY, 1);    /* the magnifier does nothing */
  press_icon (GTK_ENTRY_ICON_SECONDARY, 3);  /* nor a right click */
  g_assert_cmpint (settings_opened, ==, 0);
  g_assert_true (gtk_widget_get_visible (win));
  press_icon (GTK_ENTRY_ICON_SECONDARY, 1);
  g_assert_cmpint (settings_opened, ==, 1);
  g_assert_false (gtk_widget_get_visible (win));
  nut_launcher_set_settings_cb (l, NULL, NULL);
  g_assert_cmpint (gtk_entry_get_icon_storage_type (GTK_ENTRY (entry), GTK_ENTRY_ICON_SECONDARY), ==, GTK_IMAGE_EMPTY);
}

static double
text_lightness (void)
{
  GdkRGBA c;
  spin (400); /* restyled on the next frame, then the theme's colour transition */
  GtkStyleContext *sc = gtk_widget_get_style_context (entry);
  gtk_style_context_get_color (sc, gtk_style_context_get_state (sc), &c);
  return (c.red + c.green + c.blue) / 3;
}

static void
test_theme (void)
{
  open_popup ();
  nut_launcher_set_text (l, "?");
  double automatic = text_lightness ();
  nut_launcher_set_theme (l, NUT_THEME_DARK);
  g_assert_cmpfloat (text_lightness (), >, 0.8);
  nut_launcher_set_opacity (l, 0.5); /* keeps the theme */
  g_assert_cmpfloat (text_lightness (), >, 0.8);
  nut_launcher_set_theme (l, NUT_THEME_LIGHT);
  g_assert_cmpfloat (text_lightness (), <, 0.2);
  nut_launcher_set_theme (l, 99); /* out of range: clamped */
  nut_launcher_set_theme (l, NUT_THEME_AUTO);
  g_assert_cmpfloat (text_lightness (), ==, automatic);
  nut_launcher_set_opacity (l, 0.95);
  nut_launcher_hide (l);
}

static void
test_icon (void)
{
  GdkRGBA c = { 1, 1, 1, 1 };
  for (int size = -1; size < 130; size += 7)
    for (int scale = 0; scale < 4; scale++)
      {
        cairo_surface_t *s = nut_icon_surface (size, scale, &c);
        g_assert_cmpint (cairo_surface_status (s), ==, CAIRO_STATUS_SUCCESS);
        cairo_surface_destroy (s);
        GdkPixbuf *pb = nut_gear_pixbuf (size, &c);
        g_assert_nonnull (pb);
        g_object_unref (pb);
        for (int g = NUT_GLYPH_PAUSE; g <= NUT_GLYPH_CLOSE; g++)
          {
            pb = nut_glyph_pixbuf (g, size, &c);
            g_assert_nonnull (pb);
            g_object_unref (pb);
          }
      }
}

int
main (int argc, char **argv)
{
  if (!g_getenv ("NUT_UI_TEST"))
    {
      g_printerr ("run this through tests/run-ui.sh (make check-ui)\n");
      return 2;
    }
  gtk_test_init (&argc, &argv, NULL);
  g_log_set_always_fatal (G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
  nut_files_set_enabled (FALSE);
  /* wait for the window manager */
  for (int i = 0; i < 300 && !gdk_x11_screen_supports_net_wm_hint (gdk_screen_get_default (),
                                gdk_atom_intern ("_NET_ACTIVE_WINDOW", FALSE)); i++)
    spin (20);
  if (g_str_equal (g_getenv ("NUT_UI_TEST"), "on"))
    WAIT_FOR (gdk_screen_is_composited (gdk_screen_get_default ()));
  launcher_new ();

  g_test_add_func ("/ui/open-close", test_open_close);
  g_test_add_func ("/ui/focus-out", test_focus_out);
  g_test_add_func ("/ui/keys", test_keys);
  g_test_add_func ("/ui/help", test_help);
  g_test_add_func ("/ui/composing", test_composing);
  g_test_add_func ("/ui/system-actions", test_system_actions);
  g_test_add_func ("/ui/copy-results", test_copy_results);
  g_test_add_func ("/ui/path-completion", test_path_completion);
  g_test_add_func ("/ui/broken-names", test_broken_names);
  g_test_add_func ("/ui/random-input", test_random_input);
  g_test_add_func ("/ui/timer-rows", test_timer_rows);
  g_test_add_func ("/ui/timer-windows", test_timer_windows);
  g_test_add_func ("/ui/recreate", test_recreate);
  g_test_add_func ("/ui/clipboard", test_clipboard);
  g_test_add_func ("/ui/windows", test_windows);
  g_test_add_func ("/ui/settings-button", test_settings_button);
  g_test_add_func ("/ui/links-launcher", test_links_launcher);
  g_test_add_func ("/ui/links-editor", test_links_editor);
  g_test_add_func ("/ui/theme", test_theme);
  g_test_add_func ("/ui/icon", test_icon);
  int rc = g_test_run ();
  nut_launcher_free (l);
  nut_emoji_shutdown ();
  nut_apps_shutdown ();
  return rc;
}
