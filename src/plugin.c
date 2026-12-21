/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* xfce4-panel plugin glue: panel button, hotkey registration, settings. */
#include "nut.h"
#include <libxfce4panel/libxfce4panel.h>
#include <libxfce4util/libxfce4util.h>
#include <xfconf/xfconf.h>
#include <string.h>

#define PLUGIN_NAME     "nut-launcher"
#define POPUP_COMMAND   "xfce4-panel --plugin-event=" PLUGIN_NAME ":popup:bool:true"
#define DEFAULT_ACCEL   "<Super>space"
#define DEFAULT_OPACITY 95 /* percent */
#define DEFAULT_WEB     "https://www.google.com/search?q=%s"
#define SHORTCUTS_CH    "xfce4-keyboard-shortcuts"

typedef struct {
  XfcePanelPlugin *plugin;
  GtkWidget *button;
  GtkWidget *image;
  GtkWidget *time_label;   /* remaining time of the soonest timer */
  int panel_size;
  NutLauncher *launcher;
  gboolean xfconf_ok;

  char *web_url;
  gboolean file_search;
  gboolean clip_history;
  gboolean timer_on_panel;
  NutIconColor icon_color;
  NutTheme theme;
  int opacity; /* percent */
  char *language; /* "" = follow the system */

  /* settings dialog */
  GtkWidget *dialog;
  GtkWidget *accel_button;
  GtkWidget *accel_status;
  gboolean capturing;

  guint prewarm_id;
  guint reopen_id;
} Nut;

/* ------------------------------------------------------------ shortcuts */

static XfconfChannel *
shortcuts_channel (Nut *n)
{
  return n->xfconf_ok ? xfconf_channel_get (SHORTCUTS_CH) : NULL;
}

/* Find the accelerator currently bound to our popup command, if any. */
static char *
current_accel (Nut *n)
{
  XfconfChannel *ch = shortcuts_channel (n);
  if (!ch)
    return NULL;
  char *found = NULL;
  GHashTable *props = xfconf_channel_get_properties (ch, "/commands/custom");
  if (props)
    {
      GHashTableIter it;
      gpointer k, v;
      g_hash_table_iter_init (&it, props);
      while (g_hash_table_iter_next (&it, &k, &v))
        {
          GValue *val = v;
          if (G_VALUE_HOLDS_STRING (val) && g_strcmp0 (g_value_get_string (val), POPUP_COMMAND) == 0)
            {
              found = g_strdup ((const char *) k + strlen ("/commands/custom/"));
              break;
            }
        }
      g_hash_table_destroy (props);
    }
  return found;
}

static void
remove_our_shortcuts (Nut *n)
{
  char *a;
  XfconfChannel *ch = shortcuts_channel (n);
  if (!ch)
    return;
  /* bounded: a locked or system-wide entry survives the reset */
  for (int i = 0; i < 16 && (a = current_accel (n)); i++)
    {
      char *prop = g_strconcat ("/commands/custom/", a, NULL);
      xfconf_channel_reset_property (ch, prop, FALSE);
      g_free (prop);
      g_free (a);
    }
}

/* Returns the description of what `accel` is already bound to, or NULL. */
static char *
accel_conflict (Nut *n, const char *accel)
{
  XfconfChannel *ch = shortcuts_channel (n);
  if (!ch)
    return NULL;
  char *p1 = g_strconcat ("/commands/custom/", accel, NULL);
  char *p2 = g_strconcat ("/xfwm4/custom/", accel, NULL);
  char *res = NULL;
  if (xfconf_channel_has_property (ch, p1))
    {
      char *v = xfconf_channel_get_string (ch, p1, NULL);
      if (g_strcmp0 (v, POPUP_COMMAND) != 0)
        res = g_strdup_printf (_("the command “%s”"), v ? v : "");
      g_free (v);
    }
  else if (xfconf_channel_has_property (ch, p2))
    {
      char *v = xfconf_channel_get_string (ch, p2, NULL);
      res = g_strdup_printf (_("the window action “%s”"), v ? v : "");
      g_free (v);
    }
  g_free (p1);
  g_free (p2);
  return res;
}

static gboolean
set_accel (Nut *n, const char *accel)
{
  XfconfChannel *ch = shortcuts_channel (n);
  if (!ch)
    return FALSE;
  remove_our_shortcuts (n);
  if (!accel || !*accel)
    return TRUE;
  char *prop = g_strconcat ("/commands/custom/", accel, NULL);
  gboolean ok = xfconf_channel_set_string (ch, prop, POPUP_COMMAND);
  g_free (prop);
  return ok;
}

/* ---------------------------------------------------------- settings rc */

static void
load_settings (Nut *n)
{
  n->web_url = g_strdup (DEFAULT_WEB);
  n->file_search = TRUE;
  n->clip_history = TRUE;
  n->timer_on_panel = TRUE;
  n->opacity = DEFAULT_OPACITY;
  n->language = g_strdup ("");
  gboolean first_run = TRUE;

  char *file = xfce_panel_plugin_lookup_rc_file (n->plugin);
  if (file)
    {
      XfceRc *rc = xfce_rc_simple_open (file, TRUE);
      if (rc)
        {
          g_free (n->web_url);
          n->web_url = g_strdup (xfce_rc_read_entry (rc, "web_url", DEFAULT_WEB));
          n->file_search = xfce_rc_read_bool_entry (rc, "file_search", TRUE);
          n->clip_history = xfce_rc_read_bool_entry (rc, "clip_history", TRUE);
          n->timer_on_panel = xfce_rc_read_bool_entry (rc, "timer_on_panel", TRUE);
          n->opacity = CLAMP (xfce_rc_read_int_entry (rc, "opacity", DEFAULT_OPACITY), 30, 100);
          g_free (n->language);
          n->language = g_strdup (xfce_rc_read_entry (rc, "language", ""));
          n->theme = CLAMP (xfce_rc_read_int_entry (rc, "theme", NUT_THEME_AUTO), NUT_THEME_AUTO, NUT_THEME_DARK);
          n->icon_color = CLAMP (xfce_rc_read_int_entry (rc, "icon_color", NUT_ICON_AUTO),
                                 NUT_ICON_AUTO, NUT_ICON_BLACK);
          first_run = !xfce_rc_read_bool_entry (rc, "initialized", FALSE);
          xfce_rc_close (rc);
        }
      g_free (file);
    }

  if (first_run)
    {
      /* register the default hotkey once, unless it is taken already */
      char *cur = current_accel (n);
      char *conflict = accel_conflict (n, DEFAULT_ACCEL);
      if (!cur && !conflict)
        set_accel (n, DEFAULT_ACCEL);
      g_free (cur);
      g_free (conflict);
    }
}

static void
save_settings (Nut *n)
{
  char *file = xfce_panel_plugin_save_location (n->plugin, TRUE);
  if (!file)
    return;
  XfceRc *rc = xfce_rc_simple_open (file, FALSE);
  g_free (file);
  if (!rc)
    return;
  xfce_rc_write_entry (rc, "web_url", n->web_url);
  xfce_rc_write_bool_entry (rc, "file_search", n->file_search);
  xfce_rc_write_bool_entry (rc, "clip_history", n->clip_history);
  xfce_rc_write_bool_entry (rc, "timer_on_panel", n->timer_on_panel);
  xfce_rc_write_int_entry (rc, "icon_color", n->icon_color);
  xfce_rc_write_int_entry (rc, "opacity", n->opacity);
  xfce_rc_write_int_entry (rc, "theme", n->theme);
  xfce_rc_write_entry (rc, "language", n->language);
  xfce_rc_write_bool_entry (rc, "initialized", TRUE);
  xfce_rc_close (rc);
}

static void
update_panel_icon (Nut *n)
{
  if (!n->image)
    return;
  /* AUTO follows the panel button's text colour (white on dark panels) */
  GdkRGBA c;
  nut_icon_color_for_mode (n->icon_color, n->button, &c);
  cairo_surface_t *s = nut_icon_surface (xfce_panel_plugin_get_icon_size (n->plugin),
                                         gtk_widget_get_scale_factor (n->image), &c);
  gtk_image_set_from_surface (GTK_IMAGE (n->image), s);
  cairo_surface_destroy (s);
}

static void
on_button_style_updated (GtkWidget *w, Nut *n)
{
  if (n->icon_color == NUT_ICON_AUTO)
    update_panel_icon (n);
}

static void
apply_settings (Nut *n)
{
  update_panel_icon (n);
  nut_files_set_enabled (n->file_search);
  nut_clip_set_enabled (n->clip_history);
  if (n->launcher)
    {
      nut_launcher_set_web_url (n->launcher, n->web_url);
      nut_launcher_set_opacity (n->launcher, n->opacity / 100.0);
      nut_launcher_set_theme (n->launcher, n->theme);
    }
}

/* ------------------------------------------------------------- launcher */

static void on_configure (XfcePanelPlugin *plugin, Nut *n);

/* the gear button in the launcher's entry */
static void
open_properties (gpointer data)
{
  Nut *n = data;
  on_configure (n->plugin, n);
}

static NutLauncher *
get_launcher (Nut *n)
{
  if (!n->launcher)
    {
      n->launcher = nut_launcher_new ();
      nut_launcher_set_settings_cb (n->launcher, open_properties, n);
      nut_launcher_set_web_url (n->launcher, n->web_url);
      nut_launcher_set_opacity (n->launcher, n->opacity / 100.0);
      nut_launcher_set_theme (n->launcher, n->theme);
    }
  return n->launcher;
}

static gboolean
prewarm (gpointer data)
{
  Nut *n = data;
  n->prewarm_id = 0;
  get_launcher (n);
  nut_files_refresh (FALSE);
  return G_SOURCE_REMOVE;
}

static void
on_button_clicked (GtkButton *b, Nut *n)
{
  nut_launcher_toggle (get_launcher (n));
}

static gboolean
on_remote_event (XfcePanelPlugin *plugin, const char *name, const GValue *value, Nut *n)
{
  if (g_strcmp0 (name, "popup") != 0)
    return FALSE;
  nut_launcher_toggle (get_launcher (n));
  return TRUE;
}

/* Called every second while a timer runs, and when timers change. */
static void
update_timer_display (gpointer data)
{
  Nut *n = data;
  char *status = nut_timer_status ();
  gboolean horizontal = xfce_panel_plugin_get_mode (n->plugin) == XFCE_PANEL_PLUGIN_MODE_HORIZONTAL;
  gboolean show = status && n->timer_on_panel && horizontal;

  if (show)
    gtk_label_set_text (GTK_LABEL (n->time_label), status);
  if (gtk_widget_get_visible (n->time_label) != show)
    {
      gtk_widget_set_visible (n->time_label, show);
      /* square button normally, grow sideways while the time is shown */
      gtk_widget_set_size_request (n->button, show ? -1 : n->panel_size, n->panel_size);
    }

  char *tip = nut_timer_tooltip ();
  gtk_widget_set_tooltip_text (n->button, tip ? tip : "Nut Launcher");
  g_free (tip);
  g_free (status);
}

static gboolean
on_size_changed (XfcePanelPlugin *plugin, int size, Nut *n)
{
  size /= xfce_panel_plugin_get_nrows (plugin);
  n->panel_size = size;
  gtk_widget_set_size_request (n->button, gtk_widget_get_visible (n->time_label) ? -1 : size, size);
  update_panel_icon (n);
  return TRUE;
}

static void
on_mode_changed (XfcePanelPlugin *plugin, XfcePanelPluginMode mode, Nut *n)
{
  update_timer_display (n);
}

/* ------------------------------------------------------- settings dialog */

static void
update_accel_label (Nut *n)
{
  char *a = current_accel (n);
  if (a)
    {
      guint key;
      GdkModifierType mods;
      gtk_accelerator_parse (a, &key, &mods);
      char *label = gtk_accelerator_get_label (key, mods);
      gtk_button_set_label (GTK_BUTTON (n->accel_button), label);
      g_free (label);
    }
  else
    gtk_button_set_label (GTK_BUTTON (n->accel_button), _("(none)"));
  g_free (a);
}

static void
stop_capture (Nut *n)
{
  if (!n->capturing)
    return;
  n->capturing = FALSE;
  gdk_seat_ungrab (gdk_display_get_default_seat (gtk_widget_get_display (n->dialog)));
  update_accel_label (n);
}

static gboolean
on_capture_key (GtkWidget *w, GdkEventKey *ev, Nut *n)
{
  if (!n->capturing)
    return FALSE;
  if (ev->is_modifier)
    return TRUE;

  GdkModifierType mods = ev->state & gtk_accelerator_get_default_mod_mask ();
  guint key = gdk_keyval_to_lower (ev->keyval);

  if (key == GDK_KEY_Escape && !mods)
    {
      stop_capture (n);
      gtk_label_set_text (GTK_LABEL (n->accel_status), "");
      return TRUE;
    }
  if (key == GDK_KEY_BackSpace && !mods)
    {
      stop_capture (n);
      set_accel (n, NULL);
      update_accel_label (n);
      gtk_label_set_text (GTK_LABEL (n->accel_status), _("Shortcut removed"));
      return TRUE;
    }

  char *accel = gtk_accelerator_name (key, mods);
  stop_capture (n);
  char *conflict = accel_conflict (n, accel);
  if (conflict)
    {
      /* TRANSLATORS: "<Super>space is already assigned to the command “foo”" */
      char *msg = g_strdup_printf (_("%s is already assigned to %s"), accel, conflict);
      gtk_label_set_text (GTK_LABEL (n->accel_status), msg);
      g_free (msg);
      g_free (conflict);
    }
  else if (set_accel (n, accel))
    {
      update_accel_label (n);
      gtk_label_set_text (GTK_LABEL (n->accel_status), _("Shortcut set"));
    }
  else
    gtk_label_set_text (GTK_LABEL (n->accel_status), _("Failed to set the shortcut"));
  g_free (accel);
  return TRUE;
}

static void
on_accel_clicked (GtkButton *b, Nut *n)
{
  if (!n->xfconf_ok)
    return;
  GdkSeat *seat = gdk_display_get_default_seat (gtk_widget_get_display (n->dialog));
  if (gdk_seat_grab (seat, gtk_widget_get_window (n->dialog), GDK_SEAT_CAPABILITY_KEYBOARD,
                     FALSE, NULL, NULL, NULL, NULL) != GDK_GRAB_SUCCESS)
    {
      gtk_label_set_text (GTK_LABEL (n->accel_status), _("Could not grab the keyboard"));
      return;
    }
  n->capturing = TRUE;
  gtk_button_set_label (b, _("Press a key… (Esc: cancel / BackSpace: clear)"));
}

static void
on_web_changed (GtkEntry *e, Nut *n)
{
  g_free (n->web_url);
  n->web_url = g_strdup (gtk_entry_get_text (e));
}

static void
on_timer_panel_toggled (GtkToggleButton *t, Nut *n)
{
  n->timer_on_panel = gtk_toggle_button_get_active (t);
  update_timer_display (n);
}

static void
on_clip_toggled (GtkToggleButton *t, Nut *n)
{
  n->clip_history = gtk_toggle_button_get_active (t);
}

static void
on_files_toggled (GtkToggleButton *t, Nut *n)
{
  n->file_search = gtk_toggle_button_get_active (t);
}

static void
on_icon_color_changed (GtkComboBox *c, Nut *n)
{
  n->icon_color = gtk_combo_box_get_active (c);
  update_panel_icon (n);
}

static void
on_theme_changed (GtkComboBox *c, Nut *n)
{
  n->theme = gtk_combo_box_get_active (c);
  nut_launcher_set_theme (get_launcher (n), n->theme);
}

static void
on_opacity_changed (GtkRange *r, Nut *n)
{
  n->opacity = (int) gtk_range_get_value (r);
  /* applied immediately; visible the next time the popup opens */
  nut_launcher_set_opacity (get_launcher (n), n->opacity / 100.0);
}

static void
on_dialog_response (GtkDialog *d, int resp, Nut *n)
{
  if (n->reopen_id)
    g_source_remove (n->reopen_id);
  n->reopen_id = 0;
  stop_capture (n);
  if (!strstr (n->web_url, "%s"))
    {
      g_free (n->web_url);
      n->web_url = g_strdup (DEFAULT_WEB);
    }
  save_settings (n);
  apply_settings (n);
  nut_files_refresh (FALSE);
  gtk_widget_destroy (GTK_WIDGET (d));
  n->dialog = NULL;
  xfce_panel_plugin_unblock_menu (n->plugin);
}

/* Rebuild the properties dialog in the new language (from idle, not from
 * inside the combo box's own signal handler). */
static gboolean
reopen_dialog (gpointer data)
{
  Nut *n = data;
  n->reopen_id = 0;
  if (n->dialog)
    {
      on_dialog_response (GTK_DIALOG (n->dialog), GTK_RESPONSE_CLOSE, n);
      on_configure (n->plugin, n);
    }
  return G_SOURCE_REMOVE;
}

static void
on_language_changed (GtkComboBox *c, Nut *n)
{
  const char *code = gtk_combo_box_get_active_id (c);
  if (!code || g_strcmp0 (code, n->language) == 0)
    return;
  g_free (n->language);
  n->language = g_strdup (code);
  nut_i18n_set_language (n->language);
  save_settings (n);

  /* everything built with the old language is recreated on next use */
  nut_apps_invalidate ();
  g_clear_pointer (&n->launcher, nut_launcher_free);
  update_timer_display (n);
  if (!n->reopen_id)
    n->reopen_id = g_idle_add (reopen_dialog, n);
}

static GtkWidget *
grid_label (const char *text)
{
  GtkWidget *l = gtk_label_new (text);
  gtk_label_set_xalign (GTK_LABEL (l), 0);
  return l;
}

static void
on_configure (XfcePanelPlugin *plugin, Nut *n)
{
  if (n->dialog)
    {
      gtk_window_present (GTK_WINDOW (n->dialog));
      return;
    }
  xfce_panel_plugin_block_menu (plugin);

  n->dialog = gtk_dialog_new_with_buttons (_("Nut Launcher Properties"),
                                           GTK_WINDOW (gtk_widget_get_toplevel (GTK_WIDGET (plugin))),
                                           GTK_DIALOG_DESTROY_WITH_PARENT,
                                           _("_Close"), GTK_RESPONSE_CLOSE, NULL);
  g_signal_connect (n->dialog, "destroy", G_CALLBACK (gtk_widget_destroyed), &n->dialog);
  gtk_window_set_icon_name (GTK_WINDOW (n->dialog), "nut-launcher-symbolic");
  gtk_window_set_position (GTK_WINDOW (n->dialog), GTK_WIN_POS_CENTER);

  GtkWidget *grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
  gtk_container_set_border_width (GTK_CONTAINER (grid), 12);
  gtk_box_pack_start (GTK_BOX (gtk_dialog_get_content_area (GTK_DIALOG (n->dialog))), grid, TRUE, TRUE, 0);

  gtk_grid_attach (GTK_GRID (grid), grid_label (_("Shortcut:")), 0, 0, 1, 1);

  gtk_grid_attach (GTK_GRID (grid), grid_label (_("Language:")), 0, 4, 1, 1);
  GtkWidget *lang = gtk_combo_box_text_new ();
  GPtrArray *langs = nut_i18n_languages ();
  for (guint i = 0; i < langs->len; i++)
    {
      const char *code = langs->pdata[i];
      /* languages are listed by their own name, so they stay recognisable */
      gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (lang), code,
                                 *code ? nut_i18n_language_name (code)
                                       : _("Automatic (system language)"));
    }
  g_ptr_array_unref (langs);
  if (!gtk_combo_box_set_active_id (GTK_COMBO_BOX (lang), n->language))
    gtk_combo_box_set_active (GTK_COMBO_BOX (lang), 0);
  g_signal_connect (lang, "changed", G_CALLBACK (on_language_changed), n);
  gtk_grid_attach (GTK_GRID (grid), lang, 1, 4, 1, 1);
  n->accel_button = gtk_button_new ();
  gtk_widget_set_hexpand (n->accel_button, TRUE);
  gtk_widget_set_sensitive (n->accel_button, n->xfconf_ok);
  g_signal_connect (n->accel_button, "clicked", G_CALLBACK (on_accel_clicked), n);
  gtk_grid_attach (GTK_GRID (grid), n->accel_button, 1, 0, 1, 1);
  update_accel_label (n);

  n->accel_status = gtk_label_new (n->xfconf_ok ? "" : _("Cannot connect to xfconf"));
  gtk_label_set_xalign (GTK_LABEL (n->accel_status), 0);
  gtk_style_context_add_class (gtk_widget_get_style_context (n->accel_status), "dim-label");
  gtk_grid_attach (GTK_GRID (grid), n->accel_status, 1, 1, 1, 1);

  gtk_grid_attach (GTK_GRID (grid), grid_label (_("Web search URL:")), 0, 2, 1, 1);
  GtkWidget *web = gtk_entry_new ();
  gtk_entry_set_text (GTK_ENTRY (web), n->web_url);
  /* xgettext:no-c-format */
  gtk_widget_set_tooltip_text (web, _("%s is replaced with the search terms"));
  gtk_entry_set_width_chars (GTK_ENTRY (web), 40);
  g_signal_connect (web, "changed", G_CALLBACK (on_web_changed), n);
  gtk_grid_attach (GTK_GRID (grid), web, 1, 2, 1, 1);

  gtk_grid_attach (GTK_GRID (grid), grid_label (_("Panel icon color:")), 0, 3, 1, 1);
  GtkWidget *color = gtk_combo_box_text_new ();
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (color), _("Automatic (panel text color)"));
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (color), _("White"));
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (color), _("Black"));
  gtk_combo_box_set_active (GTK_COMBO_BOX (color), n->icon_color);
  g_signal_connect (color, "changed", G_CALLBACK (on_icon_color_changed), n);
  gtk_grid_attach (GTK_GRID (grid), color, 1, 3, 1, 1);

  gtk_grid_attach (GTK_GRID (grid), grid_label (_("Launcher theme:")), 0, 5, 1, 1);
  GtkWidget *theme = gtk_combo_box_text_new ();
  /* order matches NutTheme */
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (theme), _("Automatic (desktop theme)"));
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (theme), _("Light"));
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (theme), _("Dark"));
  gtk_combo_box_set_active (GTK_COMBO_BOX (theme), n->theme);
  g_signal_connect (theme, "changed", G_CALLBACK (on_theme_changed), n);
  gtk_grid_attach (GTK_GRID (grid), theme, 1, 5, 1, 1);

  gtk_grid_attach (GTK_GRID (grid), grid_label (_("Background opacity:")), 0, 6, 1, 1);
  GtkWidget *op = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 30, 100, 1);
  gtk_range_set_value (GTK_RANGE (op), n->opacity);
  gtk_scale_set_value_pos (GTK_SCALE (op), GTK_POS_RIGHT);
  gtk_scale_add_mark (GTK_SCALE (op), DEFAULT_OPACITY, GTK_POS_BOTTOM, NULL);
  /* xgettext:no-c-format */
  gtk_widget_set_tooltip_text (op, _("100% is fully opaque. Only has an effect while a compositor (e.g. picom) is running"));
  g_signal_connect (op, "value-changed", G_CALLBACK (on_opacity_changed), n);
  gtk_grid_attach (GTK_GRID (grid), op, 1, 6, 1, 1);

  GtkWidget *files = gtk_check_button_new_with_label (_("Search files in the home folder"));
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (files), n->file_search);
  g_signal_connect (files, "toggled", G_CALLBACK (on_files_toggled), n);
  gtk_grid_attach (GTK_GRID (grid), files, 0, 7, 2, 1);

  GtkWidget *clip = gtk_check_button_new_with_label (_("Record clipboard history (kept in memory only, cleared on logout)"));
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (clip), n->clip_history);
  gtk_widget_set_tooltip_text (clip, _("Text copied by password managers is never recorded"));
  g_signal_connect (clip, "toggled", G_CALLBACK (on_clip_toggled), n);
  gtk_grid_attach (GTK_GRID (grid), clip, 0, 8, 2, 1);

  GtkWidget *tp = gtk_check_button_new_with_label (_("Show the timer countdown on the panel"));
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (tp), n->timer_on_panel);
  g_signal_connect (tp, "toggled", G_CALLBACK (on_timer_panel_toggled), n);
  gtk_grid_attach (GTK_GRID (grid), tp, 0, 9, 2, 1);

  GtkWidget *help = gtk_label_new (
    _("Type ? in the launcher to see all commands."));
  gtk_label_set_xalign (GTK_LABEL (help), 0);
  gtk_style_context_add_class (gtk_widget_get_style_context (help), "dim-label");
  gtk_grid_attach (GTK_GRID (grid), help, 0, 10, 2, 1);

  g_signal_connect (n->dialog, "key-press-event", G_CALLBACK (on_capture_key), n);
  g_signal_connect (n->dialog, "response", G_CALLBACK (on_dialog_response), n);
  gtk_widget_show_all (n->dialog);
}

static void
on_about (XfcePanelPlugin *plugin, Nut *n)
{
  gtk_show_about_dialog (NULL,
                         "program-name", "Nut Launcher",
                         "comments", _("A Spotlight-like application launcher"),
                         "logo-icon-name", "nut-launcher-symbolic",
                         "version", "0.1.0",
                         "license-type", GTK_LICENSE_GPL_2_0,
                         NULL);
}

/* ------------------------------------------------------------ lifecycle */

static void
on_free_data (XfcePanelPlugin *plugin, Nut *n)
{
  if (n->prewarm_id)
    g_source_remove (n->prewarm_id);
  if (n->reopen_id)
    g_source_remove (n->reopen_id);
  if (n->dialog)
    gtk_widget_destroy (n->dialog);
  nut_launcher_free (n->launcher);
  nut_files_shutdown ();
  nut_clip_shutdown ();
  nut_timer_shutdown ();
  nut_cmd_shutdown ();
  nut_emoji_shutdown ();
  nut_apps_shutdown ();
  g_free (n->web_url);
  g_free (n->language);
  if (n->xfconf_ok)
    xfconf_shutdown ();
  g_free (n);
}

static void
on_removed (XfcePanelPlugin *plugin, Nut *n)
{
  /* plugin deleted from the panel: drop our hotkey too */
  remove_our_shortcuts (n);
}

static void
construct (XfcePanelPlugin *plugin)
{
  xfce_textdomain (GETTEXT_PACKAGE, LOCALEDIR, "UTF-8");

  Nut *n = g_new0 (Nut, 1);
  n->plugin = plugin;

  GError *err = NULL;
  n->xfconf_ok = xfconf_init (&err);
  if (!n->xfconf_ok)
    {
      g_warning ("nut-launcher: xfconf: %s", err ? err->message : "?");
      g_clear_error (&err);
    }

  load_settings (n);
  nut_i18n_set_language (n->language); /* before any translated widget exists */
  save_settings (n);
  nut_clip_init ();

  n->button = xfce_panel_create_button ();
  gtk_widget_set_tooltip_text (n->button, "Nut Launcher");
  n->image = gtk_image_new ();
  GtkWidget *bbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_halign (bbox, GTK_ALIGN_CENTER);
  n->time_label = gtk_label_new (NULL);
  {
    /* tabular digits so the countdown does not jitter */
    GtkCssProvider *p = gtk_css_provider_new ();
    gtk_css_provider_load_from_data (p, "label { font-feature-settings: \"tnum\"; }", -1, NULL);
    gtk_style_context_add_provider (gtk_widget_get_style_context (n->time_label),
                                    GTK_STYLE_PROVIDER (p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref (p);
  }
  g_signal_connect (n->button, "style-updated", G_CALLBACK (on_button_style_updated), n);
  gtk_box_pack_start (GTK_BOX (bbox), n->image, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (bbox), n->time_label, FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (n->button), bbox);
  gtk_container_add (GTK_CONTAINER (plugin), n->button);
  xfce_panel_plugin_add_action_widget (plugin, n->button);
  xfce_panel_plugin_set_small (plugin, TRUE);
  gtk_widget_show_all (n->button);
  gtk_widget_hide (n->time_label);
  apply_settings (n);

  g_signal_connect (n->button, "clicked", G_CALLBACK (on_button_clicked), n);
  g_signal_connect (plugin, "remote-event", G_CALLBACK (on_remote_event), n);
  g_signal_connect (plugin, "size-changed", G_CALLBACK (on_size_changed), n);
  g_signal_connect (plugin, "mode-changed", G_CALLBACK (on_mode_changed), n);
  g_signal_connect (plugin, "configure-plugin", G_CALLBACK (on_configure), n);
  g_signal_connect (plugin, "about", G_CALLBACK (on_about), n);
  g_signal_connect (plugin, "free-data", G_CALLBACK (on_free_data), n);
  g_signal_connect (plugin, "removed", G_CALLBACK (on_removed), n);

  /* restores timers saved before a panel restart */
  nut_timer_init (update_timer_display, n);
  update_timer_display (n);

  xfce_panel_plugin_menu_show_configure (plugin);
  xfce_panel_plugin_menu_show_about (plugin);

  /* build caches shortly after login, off the critical path */
  n->prewarm_id = g_timeout_add_seconds (3, prewarm, n);
}

XFCE_PANEL_PLUGIN_REGISTER (construct);
