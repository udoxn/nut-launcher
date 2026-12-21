/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* One small window per running timer, stacked down from the top-right
 * corner of the screen: remaining time, label, pause/resume and delete.
 * The windows never take the keyboard focus. */
#include "nut.h"
#include <string.h>

#define MARGIN  12   /* from the screen edges */
#define GAP     6    /* between windows */
#define WIDTH   250

typedef struct {
  guint id;
  GtkWidget *win, *frame, *time, *label, *pause, *close;
  gboolean paused;
} TimerWin;

static GList *wins; /* TimerWin*, in creation (= timer id) order */

static void
tw_free (gpointer p)
{
  TimerWin *w = p;
  gtk_widget_destroy (w->win);
  g_free (w);
}

static void
set_glyph (GtkWidget *button, NutGlyph glyph)
{
  GdkRGBA c;
  GtkStyleContext *sc = gtk_widget_get_style_context (button);
  gtk_style_context_get_color (sc, gtk_style_context_get_state (sc), &c);
  GdkPixbuf *pb = nut_glyph_pixbuf (glyph, 14, &c);
  gtk_button_set_image (GTK_BUTTON (button), gtk_image_new_from_pixbuf (pb));
  g_object_unref (pb);
}

static void
update_glyphs (TimerWin *w)
{
  set_glyph (w->pause, w->paused ? NUT_GLYPH_PLAY : NUT_GLYPH_PAUSE);
  set_glyph (w->close, NUT_GLYPH_CLOSE);
}

static void
on_style_updated (GtkWidget *widget, TimerWin *w)
{
  update_glyphs (w); /* follow the text colour (theme) */
}

static void
on_pause (GtkButton *b, TimerWin *w)
{
  nut_timer_toggle_pause (w->id); /* comes back through nut_timerwin_update () */
}

static void
on_close (GtkButton *b, TimerWin *w)
{
  nut_timer_cancel (w->id);
}

static GtkWidget *
small_button (const char *tooltip, GCallback cb, TimerWin *w)
{
  GtkWidget *b = gtk_button_new ();
  gtk_button_set_relief (GTK_BUTTON (b), GTK_RELIEF_NONE);
  gtk_widget_set_can_focus (b, FALSE);
  gtk_widget_set_valign (b, GTK_ALIGN_CENTER);
  gtk_widget_set_tooltip_text (b, tooltip);
  g_signal_connect (b, "clicked", cb, w);
  return b;
}

static TimerWin *
tw_new (const NutTimer *t)
{
  TimerWin *w = g_new0 (TimerWin, 1);
  w->id = t->id;
  nut_style_init ();

  w->win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  GtkWindow *win = GTK_WINDOW (w->win);
  gtk_window_set_title (win, "nut-timer");
  gtk_window_set_decorated (win, FALSE);
  gtk_window_set_resizable (win, FALSE);
  gtk_window_set_skip_taskbar_hint (win, TRUE);
  gtk_window_set_skip_pager_hint (win, TRUE);
  gtk_window_set_keep_above (win, TRUE);
  gtk_window_set_accept_focus (win, FALSE);
  gtk_window_set_focus_on_map (win, FALSE);
  gtk_window_set_type_hint (win, GDK_WINDOW_TYPE_HINT_UTILITY);
  gtk_window_stick (win);
  gtk_style_context_add_class (gtk_widget_get_style_context (w->win), "nut-launcher");

  GdkScreen *screen = gtk_widget_get_screen (w->win);
  GdkVisual *rgba = gdk_screen_get_rgba_visual (screen);
  if (rgba && gdk_screen_is_composited (screen))
    {
      gtk_widget_set_visual (w->win, rgba);
      gtk_widget_set_app_paintable (w->win, TRUE);
    }

  w->frame = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkStyleContext *sc = gtk_widget_get_style_context (w->frame);
  gtk_style_context_add_class (sc, "nut-frame");
  gtk_style_context_add_class (sc, "nut-timer");
  if (!gdk_screen_is_composited (screen))
    gtk_style_context_add_class (sc, "flat");
  gtk_widget_set_size_request (w->frame, WIDTH, -1);
  gtk_container_add (GTK_CONTAINER (w->win), w->frame);

  w->time = gtk_label_new (NULL);
  gtk_style_context_add_class (gtk_widget_get_style_context (w->time), "nut-timer-time");
  gtk_box_pack_start (GTK_BOX (w->frame), w->time, FALSE, FALSE, 0);

  w->label = gtk_label_new (t->label ? t->label : _("Timer"));
  gtk_label_set_xalign (GTK_LABEL (w->label), 0);
  gtk_label_set_ellipsize (GTK_LABEL (w->label), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (w->label), 1); /* never widens the window */
  gtk_style_context_add_class (gtk_widget_get_style_context (w->label), "nut-timer-label");
  gtk_box_pack_start (GTK_BOX (w->frame), w->label, TRUE, TRUE, 0);

  w->close = small_button (_("Delete"), G_CALLBACK (on_close), w);
  w->pause = small_button (NULL, G_CALLBACK (on_pause), w);
  gtk_box_pack_end (GTK_BOX (w->frame), w->close, FALSE, FALSE, 0);
  gtk_box_pack_end (GTK_BOX (w->frame), w->pause, FALSE, FALSE, 0);
  g_signal_connect (w->pause, "style-updated", G_CALLBACK (on_style_updated), w);

  w->paused = !t->paused; /* forces the first refresh below */
  gtk_widget_show_all (w->frame);
  return w;
}

static void
tw_refresh (TimerWin *w, const NutTimer *t)
{
  char *rem = nut_timer_format_remaining (nut_timer_remaining (t));
  gtk_label_set_text (GTK_LABEL (w->time), rem);
  g_free (rem);
  if (w->paused != t->paused)
    {
      w->paused = t->paused;
      GtkStyleContext *sc = gtk_widget_get_style_context (w->frame);
      if (t->paused)
        gtk_style_context_add_class (sc, "paused");
      else
        gtk_style_context_remove_class (sc, "paused");
      gtk_widget_set_tooltip_text (w->pause, t->paused ? _("Resume") : _("Pause"));
      update_glyphs (w);
    }
}

/* top-right corner of the primary monitor's work area, going down */
static void
layout (void)
{
  GdkDisplay *disp = gdk_display_get_default ();
  GdkMonitor *mon = gdk_display_get_primary_monitor (disp);
  if (!mon)
    mon = gdk_display_get_monitor (disp, 0);
  if (!mon)
    return;
  GdkRectangle wa;
  gdk_monitor_get_workarea (mon, &wa);
  int y = wa.y + MARGIN;
  for (GList *i = wins; i; i = i->next)
    {
      TimerWin *w = i->data;
      int width, height;
      gtk_widget_get_preferred_width (w->win, NULL, &width);
      gtk_widget_get_preferred_height (w->win, NULL, &height);
      gtk_window_move (GTK_WINDOW (w->win), wa.x + wa.width - width - MARGIN, y);
      y += height + GAP;
    }
}

static TimerWin *
find (guint id)
{
  for (GList *i = wins; i; i = i->next)
    if (((TimerWin *) i->data)->id == id)
      return i->data;
  return NULL;
}

static gint
cmp_id (gconstpointer a, gconstpointer b)
{
  guint x = ((const TimerWin *) a)->id, y = ((const TimerWin *) b)->id;
  return x < y ? -1 : x > y;
}

/* Called whenever timers change and every second while one runs. */
void
nut_timerwin_update (gpointer unused)
{
  gboolean moved = FALSE;
  /* windows of timers that ended or were deleted */
  for (GList *i = wins; i;)
    {
      GList *next = i->next;
      TimerWin *w = i->data;
      gboolean alive = FALSE;
      for (GList *t = nut_timer_list (); t && !alive; t = t->next)
        alive = ((NutTimer *) t->data)->id == w->id;
      if (!alive)
        {
          wins = g_list_delete_link (wins, i);
          tw_free (w);
          moved = TRUE;
        }
      i = next;
    }

  GList *added = NULL;
  for (GList *t = nut_timer_list (); t; t = t->next)
    {
      NutTimer *nt = t->data;
      TimerWin *w = find (nt->id);
      if (!w)
        {
          w = tw_new (nt);
          wins = g_list_insert_sorted (wins, w, cmp_id);
          added = g_list_prepend (added, w);
          moved = TRUE;
        }
      tw_refresh (w, nt);
    }
  if (moved)
    layout ();
  for (GList *i = added; i; i = i->next)
    gtk_widget_show (((TimerWin *) i->data)->win);
  g_list_free (added);
}

void
nut_timerwin_shutdown (void)
{
  g_list_free_full (wins, tw_free);
  wins = NULL;
}

/* for tests: the window of the nth timer (creation order), or NULL */
GtkWidget *
nut_timerwin_get (guint n)
{
  TimerWin *w = g_list_nth_data (wins, n);
  return w ? w->win : NULL;
}
