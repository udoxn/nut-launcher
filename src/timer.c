/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Timers: "t 5m", "t 1h30m 会議", "t 3分 カップ麺", "t 15:30".
 * Driven by wall-clock end times checked once a second (only while a timer
 * runs), so they survive suspend; persisted so they survive panel restarts.
 * Expiry raises a desktop notification (with a snooze action) and a sound.
 * At most NUT_TIMER_MAX run at once; each can be paused. */
#include "nut.h"
#include <string.h>
#include <stdio.h>
#include <glib/gstdio.h>

#define SNOOZE_USEC  ((gint64) 5 * 60 * G_USEC_PER_SEC)
#define MAX_DURATION ((gint64) 7 * 24 * 3600 * G_USEC_PER_SEC)
#define SOUND_FILE   "/usr/share/sounds/freedesktop/stereo/alarm-clock-elapsed.oga"

typedef NutTimer Timer;

static GList *timers;        /* sorted by end time, paused ones last */
static guint next_id = 1;
static guint tick_source;
static NutTimerChanged changed_cb;
static gpointer changed_data;
static char *store_path;

static GDBusConnection *bus;
static guint action_sub;
static GHashTable *notif_labels; /* notification id -> label (for snooze) */

static void
timer_free (gpointer p)
{
  Timer *t = p;
  g_free (t->label);
  g_slice_free (Timer, t);
}

static gint
cmp_end (gconstpointer a, gconstpointer b)
{
  gint64 x = ((const Timer *) a)->end, y = ((const Timer *) b)->end;
  return x < y ? -1 : x > y;
}

static gint
cmp_id (gconstpointer a, gconstpointer b)
{
  guint x = ((const Timer *) a)->id, y = ((const Timer *) b)->id;
  return x < y ? -1 : x > y;
}

/* --------------------------------------------------------------- persist */

static void
save (void)
{
  if (!store_path)
    return;
  if (!timers)
    {
      g_unlink (store_path);
      return;
    }
  GKeyFile *kf = g_key_file_new ();
  /* in creation order, which restoring keeps (the windows' order) */
  GList *by_id = g_list_sort (g_list_copy (timers), cmp_id);
  for (GList *l = by_id; l; l = l->next)
    {
      Timer *t = l->data;
      char grp[32];
      g_snprintf (grp, sizeof grp, "timer%u", t->id);
      g_key_file_set_int64 (kf, grp, "end", t->end);
      g_key_file_set_int64 (kf, grp, "total", t->total);
      g_key_file_set_string (kf, grp, "label", t->label ? t->label : "");
      if (t->paused)
        g_key_file_set_int64 (kf, grp, "paused_left", t->left);
    }
  g_list_free (by_id);
  char *dir = g_path_get_dirname (store_path);
  g_mkdir_with_parents (dir, 0700);
  g_free (dir);
  g_key_file_save_to_file (kf, store_path, NULL);
  g_key_file_unref (kf);
}

/* ------------------------------------------------------------- formatting */

char *
nut_timer_format_remaining (gint64 usec)
{
  gint64 s = MAX (0, (usec + G_USEC_PER_SEC - 1) / G_USEC_PER_SEC); /* round up */
  if (s >= 3600)
    return g_strdup_printf ("%" G_GINT64_FORMAT ":%02d:%02d", s / 3600, (int) (s / 60 % 60), (int) (s % 60));
  return g_strdup_printf ("%d:%02d", (int) (s / 60), (int) (s % 60));
}

static char *
format_length (gint64 usec)
{
  gint64 s = usec / G_USEC_PER_SEC;
  GString *g = g_string_new (NULL);
  if (s >= 3600)
    /* TRANSLATORS: hours part of a duration like "1h 30m"; keep the trailing space if your language uses one */
    g_string_append_printf (g, _("%dh "), (int) (s / 3600));
  if (s % 3600 >= 60)
    /* TRANSLATORS: minutes part of a duration like "1h 30m" */
    g_string_append_printf (g, _("%dm "), (int) (s % 3600 / 60));
  if (s % 60 || s == 0)
    /* TRANSLATORS: seconds part of a duration like "2m 30s" */
    g_string_append_printf (g, _("%ds "), (int) (s % 60));
  return g_strchomp (g_string_free (g, FALSE));
}

static char *
format_clock (gint64 real_usec)
{
  GDateTime *dt = g_date_time_new_from_unix_local (real_usec / G_USEC_PER_SEC);
  GDateTime *now = g_date_time_new_now_local ();
  gboolean same_day = g_date_time_get_day_of_year (dt) == g_date_time_get_day_of_year (now) &&
                      g_date_time_get_year (dt) == g_date_time_get_year (now);
  char *s = g_date_time_format (dt, same_day ? "%H:%M:%S" : "%m/%d %H:%M");
  g_date_time_unref (now);
  g_date_time_unref (dt);
  return s;
}

/* ---------------------------------------------------------- notification */

static void
play_sound (void)
{
  if (!g_file_test (SOUND_FILE, G_FILE_TEST_EXISTS))
    return;
  const char *argv[] = { "paplay", SOUND_FILE, NULL };
  char **env = nut_i18n_child_environ ();
  if (!g_spawn_async (NULL, (char **) argv, env, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                      G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL))
    gdk_display_beep (gdk_display_get_default ());
  g_strfreev (env);
}

static void
on_notify_reply (GObject *src, GAsyncResult *res, gpointer data)
{
  char *label = data;
  GVariant *v = g_dbus_connection_call_finish (G_DBUS_CONNECTION (src), res, NULL);
  if (v && notif_labels)
    {
      guint32 id;
      g_variant_get (v, "(u)", &id);
      g_hash_table_replace (notif_labels, GUINT_TO_POINTER (id), label);
      label = NULL;
    }
  if (v)
    g_variant_unref (v);
  g_free (label);
}

static void
notify (const char *summary, const char *body, const char *label, gboolean snooze)
{
  if (!bus)
    return;
  GVariantBuilder actions, hints;
  g_variant_builder_init (&actions, G_VARIANT_TYPE ("as"));
  if (snooze)
    {
      g_variant_builder_add (&actions, "s", "snooze");
      g_variant_builder_add (&actions, "s", _("Snooze 5 min"));
    }
  g_variant_builder_init (&hints, G_VARIANT_TYPE ("a{sv}"));
  g_variant_builder_add (&hints, "{sv}", "urgency", g_variant_new_byte (2)); /* critical: stays */
  g_variant_builder_add (&hints, "{sv}", "desktop-entry", g_variant_new_string ("nut-launcher"));

  g_dbus_connection_call (bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                          "org.freedesktop.Notifications", "Notify",
                          g_variant_new ("(susssasa{sv}i)", "Nut Launcher", 0, "alarm-symbolic",
                                         summary, body ? body : "", &actions, &hints, 0),
                          G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                          on_notify_reply, g_strdup (label ? label : ""));
}

static void
on_action (GDBusConnection *c, const char *sender, const char *path, const char *iface,
           const char *signal, GVariant *params, gpointer u)
{
  guint32 id;
  const char *action;
  g_variant_get (params, "(u&s)", &id, &action);
  if (!notif_labels || !g_hash_table_contains (notif_labels, GUINT_TO_POINTER (id)))
    return; /* not ours */
  if (g_strcmp0 (action, "snooze") == 0)
    {
      const char *label = g_hash_table_lookup (notif_labels, GUINT_TO_POINTER (id));
      if (!nut_timer_start (g_get_real_time () + SNOOZE_USEC, SNOOZE_USEC, label))
        g_warning ("nut-launcher: cannot snooze, %d timers are running already", NUT_TIMER_MAX);
    }
  g_hash_table_remove (notif_labels, GUINT_TO_POINTER (id));
}

static void
fire (Timer *t, gboolean late)
{
  char *len = format_length (t->total);
  char *summary = t->label && *t->label ? g_strdup_printf ("⏰ %s", t->label)
                                        : g_strdup_printf ("⏰ %s", _("Timer finished"));
  /* TRANSLATORS: %s is a duration such as "5m" */
  char *body = late ? g_strdup_printf (_("The %s timer finished while the panel was not running"), len)
                    : g_strdup_printf (_("The %s timer has finished"), len);
  notify (summary, body, t->label, TRUE);
  play_sound ();
  g_free (body);
  g_free (summary);
  g_free (len);
}

/* ------------------------------------------------------------------ tick */

static void ensure_tick (void);

static gboolean
on_tick (gpointer u)
{
  gint64 now = g_get_real_time ();
  gboolean fired = FALSE;
  while (timers && ((Timer *) timers->data)->end <= now)
    {
      Timer *t = timers->data;
      timers = g_list_delete_link (timers, timers);
      fire (t, FALSE);
      timer_free (t);
      fired = TRUE;
    }
  if (fired)
    save ();
  if (changed_cb)
    changed_cb (changed_data);
  if (!timers || ((Timer *) timers->data)->paused)
    {
      tick_source = 0; /* nothing counts down */
      return G_SOURCE_REMOVE;
    }
  return G_SOURCE_CONTINUE;
}

static void
ensure_tick (void)
{
  if (timers && !((Timer *) timers->data)->paused && !tick_source)
    tick_source = g_timeout_add_seconds (1, on_tick, NULL);
}

/* ----------------------------------------------------------------- public */

void
nut_timer_init (NutTimerChanged cb, gpointer data)
{
  changed_cb = cb;
  changed_data = data;
  if (store_path)
    return;
  store_path = g_build_filename (g_get_user_data_dir (), "nut-launcher", "timers.ini", NULL);
  notif_labels = g_hash_table_new_full (NULL, NULL, NULL, g_free);

  bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
  if (bus)
    action_sub = g_dbus_connection_signal_subscribe (bus, "org.freedesktop.Notifications",
                                                     "org.freedesktop.Notifications", "ActionInvoked",
                                                     "/org/freedesktop/Notifications", NULL,
                                                     G_DBUS_SIGNAL_FLAGS_NONE, on_action, NULL, NULL);

  /* restore timers from a previous session / panel restart */
  GKeyFile *kf = g_key_file_new ();
  if (g_key_file_load_from_file (kf, store_path, G_KEY_FILE_NONE, NULL))
    {
      gint64 now = g_get_real_time ();
      char **groups = g_key_file_get_groups (kf, NULL);
      for (char **g = groups; *g; g++)
        {
          Timer *t = g_slice_new0 (Timer);
          t->id = next_id++;
          t->end = g_key_file_get_int64 (kf, *g, "end", NULL);
          t->total = g_key_file_get_int64 (kf, *g, "total", NULL);
          t->label = g_key_file_get_string (kf, *g, "label", NULL);
          if (t->label && !*t->label)
            g_clear_pointer (&t->label, g_free);
          t->left = g_key_file_get_int64 (kf, *g, "paused_left", NULL);
          t->paused = t->left > 0;
          if (t->paused)
            t->end = G_MAXINT64;
          if (t->end <= 0 || t->total <= 0 || g_list_length (timers) >= NUT_TIMER_MAX)
            timer_free (t); /* damaged entry, or too many */
          else if (t->end <= now)
            {
              fire (t, TRUE);
              timer_free (t);
            }
          else
            timers = g_list_insert_sorted (timers, t, cmp_end);
        }
      g_strfreev (groups);
      save ();
    }
  g_key_file_unref (kf);
  ensure_tick ();
}

void
nut_timer_shutdown (void)
{
  if (tick_source)
    g_source_remove (tick_source);
  tick_source = 0;
  if (bus && action_sub)
    g_dbus_connection_signal_unsubscribe (bus, action_sub);
  action_sub = 0;
  g_clear_object (&bus);
  g_clear_pointer (&notif_labels, g_hash_table_destroy);
  /* keep the file: timers resume when the plugin comes back */
  g_list_free_full (timers, timer_free);
  timers = NULL;
  g_clear_pointer (&store_path, g_free);
  changed_cb = NULL;
}

guint
nut_timer_start (gint64 end, gint64 total, const char *label)
{
  if (g_list_length (timers) >= NUT_TIMER_MAX)
    return 0;
  Timer *t = g_slice_new0 (Timer);
  t->id = next_id++;
  t->end = end;
  t->total = total;
  t->label = g_strdup (label && *label ? label : NULL);
  timers = g_list_insert_sorted (timers, t, cmp_end);
  save ();
  ensure_tick ();
  if (changed_cb)
    changed_cb (changed_data);
  return t->id;
}

void
nut_timer_cancel (guint id)
{
  for (GList *l = timers; l; l = l->next)
    {
      Timer *t = l->data;
      if (t->id == id)
        {
          timers = g_list_delete_link (timers, l);
          timer_free (t);
          save ();
          if (changed_cb)
            changed_cb (changed_data);
          return;
        }
    }
}

guint
nut_timer_count (void)
{
  return g_list_length (timers);
}

GList *
nut_timer_list (void)
{
  return timers;
}

gint64
nut_timer_remaining (const NutTimer *t)
{
  return t->paused ? t->left : MAX (0, t->end - g_get_real_time ());
}

/* Pauses a running timer or resumes a paused one. */
gboolean
nut_timer_toggle_pause (guint id)
{
  for (GList *l = timers; l; l = l->next)
    {
      Timer *t = l->data;
      if (t->id != id)
        continue;
      gint64 now = g_get_real_time ();
      if (t->paused)
        {
          t->end = now + t->left;
          t->left = 0;
        }
      else
        {
          t->left = MAX (G_USEC_PER_SEC, t->end - now); /* never resumes as already expired */
          t->end = G_MAXINT64;
        }
      t->paused = !t->paused;
      timers = g_list_delete_link (timers, l);
      timers = g_list_insert_sorted (timers, t, cmp_end);
      save ();
      ensure_tick ();
      if (changed_cb)
        changed_cb (changed_data);
      return TRUE;
    }
  return FALSE;
}

/* ---------------------------------------------------------------- parse */

/* Parses "<duration or HH:MM> [label]". Input is NFKC-normalised so
 * full-width digits work. Returns FALSE if no time could be read. */
gboolean
nut_timer_parse (const char *arg, gint64 *end, gint64 *total, char **label)
{
  char *norm = g_utf8_normalize (arg, -1, G_NORMALIZE_ALL_COMPOSE);
  const char *p = norm ? norm : arg;
  while (*p == ' ')
    p++;
  gint64 now = g_get_real_time ();
  gint64 dur = 0;
  gboolean ok = FALSE;

  /* HH:MM alarm */
  int hh, mm, n = 0;
  if (sscanf (p, "%d:%d%n", &hh, &mm, &n) == 2 && hh >= 0 && hh < 24 && mm >= 0 && mm < 60 &&
      (p[n] == '\0' || p[n] == ' '))
    {
      GDateTime *nowdt = g_date_time_new_now_local ();
      GDateTime *at = g_date_time_new_local (g_date_time_get_year (nowdt), g_date_time_get_month (nowdt),
                                             g_date_time_get_day_of_month (nowdt), hh, mm, 0);
      gint64 t = g_date_time_to_unix (at) * G_USEC_PER_SEC;
      if (t <= now)
        {
          /* tomorrow, at the same clock time even across a DST change */
          GDateTime *next = g_date_time_add_days (at, 1);
          t = g_date_time_to_unix (next) * G_USEC_PER_SEC;
          g_date_time_unref (next);
        }
      g_date_time_unref (at);
      g_date_time_unref (nowdt);
      dur = t - now;
      p += n;
      ok = TRUE;
    }
  else
    {
      static const struct { const char *u; gint64 mul; } units[] = {
        { "時間", 3600 }, { "hours", 3600 }, { "hour", 3600 }, { "hr", 3600 }, { "h", 3600 },
        { "分", 60 }, { "minutes", 60 }, { "minute", 60 }, { "min", 60 }, { "m", 60 },
        { "秒", 1 }, { "seconds", 1 }, { "second", 1 }, { "sec", 1 }, { "s", 1 },
      };
      for (;;)
        {
          while (*p == ' ')
            p++;
          if (!g_ascii_isdigit (*p) && *p != '.')
            break;
          char *e;
          double v = g_ascii_strtod (p, &e);
          if (e == p || v < 0)
            break;
          const char *q = e;
          gint64 mul = 60; /* bare number = minutes */
          gboolean unit = FALSE;
          /* the unit may follow directly ("5m") or after spaces ("5 minutes") */
          const char *u0 = e;
          while (*u0 == ' ')
            u0++;
          for (guint i = 0; i < G_N_ELEMENTS (units); i++)
            if (g_str_has_prefix (u0, units[i].u))
              {
                const char *after = u0 + strlen (units[i].u);
                /* latin units must end the word ("5m" ok, "5mm" no) */
                if (g_ascii_isalpha (units[i].u[0]) && g_ascii_isalpha (*after))
                  continue;
                mul = units[i].mul;
                q = after;
                unit = TRUE;
                break;
              }
          if (!unit && *q && *q != ' ')
            break; /* "5x": not a duration */
          /* check in floating point: "1e400" or "99999999999h" must not
           * overflow the conversion to gint64 */
          if (!(v * mul <= (double) (MAX_DURATION / G_USEC_PER_SEC)))
            {
              dur = MAX_DURATION + 1; /* rejected below */
              ok = TRUE;
              break;
            }
          dur += (gint64) (v * mul * G_USEC_PER_SEC);
          p = q;
          ok = TRUE;
          if (dur > MAX_DURATION)
            break;
          if (!unit)
            break; /* a bare number ends the duration */
        }
    }

  if (ok && (dur <= 0 || dur > MAX_DURATION))
    ok = FALSE;
  if (ok)
    {
      while (*p == ' ')
        p++;
      *end = now + dur;
      *total = dur;
      *label = g_strdup (p);
    }
  g_free (norm);
  return ok;
}

/* ------------------------------------------------------------ launcher UI */

void
nut_timer_search (const char *arg, GPtrArray *out)
{
  gint64 end, total;
  char *label = NULL;
  GIcon *ic = g_themed_icon_new_with_default_fallbacks ("alarm-symbolic");

  gboolean full = g_list_length (timers) >= NUT_TIMER_MAX;
  if (full)
    {
      char *title = g_strdup_printf (g_dngettext (GETTEXT_PACKAGE, "Up to %d timer can run at once",
                                                  "Up to %d timers can run at once", NUT_TIMER_MAX),
                                     NUT_TIMER_MAX);
      g_ptr_array_add (out, nut_result_new (NUT_KIND_TIMER, 0, title,
                                            _("Delete a timer to start another one"), ic, NULL));
      g_free (title);
    }
  else if (nut_timer_parse (arg, &end, &total, &label))
    {
      char *len = format_length (total);
      char *clk = format_clock (end);
      char *title = *label ? g_strdup_printf (_("Start a %s timer: %s"), len, label)
                           : g_strdup_printf (_("Start a %s timer"), len);
      char *sub = g_strdup_printf (_("Ends at %s · Enter: start"), clk);
      /* re-parsed on Enter so the end time counts from then, not from typing */
      char *data = g_strconcat ("new:", arg, NULL);
      g_ptr_array_add (out, nut_result_new (NUT_KIND_TIMER, 0, title, sub, ic, data));
      g_free (data);
      g_free (sub);
      g_free (title);
      g_free (clk);
      g_free (len);
    }
  else
    g_ptr_array_add (out, nut_result_new (NUT_KIND_TIMER, 0,
                                          _("Examples: t 5m · t 1h30m meeting · t 3min tea · t 15:30"),
                                          _("A bare number means minutes (t 25 = 25 min) · Units: h m s"),
                                          ic, NULL));
  g_free (label);

  for (GList *l = timers; l; l = l->next)
    {
      Timer *t = l->data;
      char *rem = nut_timer_format_remaining (nut_timer_remaining (t));
      char *clk = t->paused ? NULL : format_clock (t->end);
      char *title = g_strdup_printf (_("%s left  %s"), rem, t->label ? t->label : "");
      char *sub = t->paused ? g_strdup (_("Paused · Enter: cancel"))
                            : g_strdup_printf (_("Ends at %s · Enter: cancel"), clk);
      char *data = g_strdup_printf ("cancel:%u", t->id);
      g_ptr_array_add (out, nut_result_new (NUT_KIND_TIMER, 0, title, sub, ic, data));
      g_free (data);
      g_free (sub);
      g_free (title);
      g_free (clk);
      g_free (rem);
    }
  g_object_unref (ic);
}

/* Executes a timer result's data. Returns TRUE if something happened. */
gboolean
nut_timer_activate (const char *data)
{
  if (!data)
    return FALSE;
  if (g_str_has_prefix (data, "new:"))
    {
      gint64 end, total;
      char *label = NULL;
      if (!nut_timer_parse (data + 4, &end, &total, &label))
        return FALSE;
      guint id = nut_timer_start (end, total, label);
      g_free (label);
      return id != 0;
    }
  if (g_str_has_prefix (data, "cancel:"))
    {
      nut_timer_cancel ((guint) g_ascii_strtoull (data + 7, NULL, 10));
      return TRUE;
    }
  return FALSE;
}
