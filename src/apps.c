/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Application provider: cached list of .desktop apps with folded search keys. */
#include "nut.h"
#include <string.h>

typedef struct {
  GAppInfo *info;
  char *id;
  char *name;      /* localized display name */
  char *f_name;    /* folded localized name */
  char *f_name_c;  /* folded untranslated Name (e.g. "Terminal" for 端末) */
  char *f_extra;   /* folded generic name + keywords */
  char *f_exec;    /* folded executable basename */
  char *f_wmclass; /* folded StartupWMClass */
  char *f_idbase;  /* folded id without .desktop and reverse-DNS prefix */
} App;

static GPtrArray *apps;
static GAppInfoMonitor *monitor;
static gboolean dirty = TRUE;

static void
app_free (gpointer p)
{
  App *a = p;
  g_object_unref (a->info);
  g_free (a->id);
  g_free (a->name);
  g_free (a->f_name);
  g_free (a->f_name_c);
  g_free (a->f_extra);
  g_free (a->f_exec);
  g_free (a->f_wmclass);
  g_free (a->f_idbase);
  g_slice_free (App, a);
}

static void
on_changed (GAppInfoMonitor *m, gpointer u)
{
  dirty = TRUE;
}

static void
rebuild (void)
{
  if (apps)
    g_ptr_array_unref (apps);
  apps = g_ptr_array_new_with_free_func (app_free);

  GList *all = g_app_info_get_all ();
  for (GList *l = all; l; l = l->next)
    {
      GAppInfo *info = l->data;
      if (!g_app_info_should_show (info))
        continue;

      App *a = g_slice_new0 (App);
      a->info = g_object_ref (info);
      a->id = g_strdup (g_app_info_get_id (info));
      a->name = g_strdup (g_app_info_get_name (info));
      a->f_name = nut_fold (a->name);

      GString *extra = g_string_new (NULL);
      if (G_IS_DESKTOP_APP_INFO (info))
        {
          GDesktopAppInfo *d = G_DESKTOP_APP_INFO (info);
          char *cname = g_desktop_app_info_get_string (d, "Name");
          if (cname && g_strcmp0 (cname, a->name) != 0)
            a->f_name_c = nut_fold (cname);
          g_free (cname);

          const char *wmc = g_desktop_app_info_get_startup_wm_class (d);
          if (wmc)
            a->f_wmclass = nut_fold (wmc);

          const char *gen = g_desktop_app_info_get_generic_name (d);
          if (gen)
            g_string_append_printf (extra, "%s ", gen);
          const char *const *kw = g_desktop_app_info_get_keywords (d);
          for (; kw && *kw; kw++)
            g_string_append_printf (extra, "%s ", *kw);
        }
      a->f_extra = nut_fold (extra->str);
      g_string_free (extra, TRUE);

      if (a->id)
        {
          char *base = g_strdup (a->id);
          if (g_str_has_suffix (base, ".desktop"))
            base[strlen (base) - 8] = '\0';
          const char *dot = strrchr (base, '.');
          a->f_idbase = nut_fold (dot ? dot + 1 : base);
          g_free (base);
        }

      const char *exe = g_app_info_get_executable (info);
      if (exe)
        {
          char *base = g_path_get_basename (exe);
          a->f_exec = nut_fold (base);
          g_free (base);
        }
      g_ptr_array_add (apps, a);
    }
  g_list_free_full (all, g_object_unref);
  dirty = FALSE;
}

void
nut_apps_init (void)
{
  if (!monitor)
    {
      monitor = g_app_info_monitor_get ();
      g_signal_connect (monitor, "changed", G_CALLBACK (on_changed), NULL);
    }
  if (dirty)
    rebuild ();
}

void
nut_apps_search (const char *needle, GPtrArray *out)
{
  nut_apps_init ();

  for (guint i = 0; i < apps->len; i++)
    {
      App *a = apps->pdata[i];
      int s = nut_match (a->f_name, needle, TRUE);
      if (a->f_name_c)
        s = MAX (s, nut_match (a->f_name_c, needle, TRUE) * 95 / 100);
      if (a->f_exec)
        s = MAX (s, nut_match (a->f_exec, needle, FALSE) * 85 / 100);
      if (s < 500 && *a->f_extra)
        s = MAX (s, nut_match (a->f_extra, needle, FALSE) * 70 / 100);
      if (s <= 0)
        continue;

      s += nut_history_boost (a->id);
      const char *desc = g_app_info_get_description (a->info);
      NutResult *r = nut_result_new (NUT_KIND_APP, s, a->name,
                                     desc ? desc : NULL,
                                     g_app_info_get_icon (a->info), a->id);
      r->app = g_object_ref (a->info);
      g_ptr_array_add (out, r);
    }
}

static gboolean
same (const char *a, const char *b)
{
  return a && b && *a && strcmp (a, b) == 0;
}

GIcon *
nut_apps_icon_for_class (const char *f_class, const char *f_instance)
{
  nut_apps_init ();
  App *weak = NULL;
  for (guint i = 0; i < apps->len; i++)
    {
      App *a = apps->pdata[i];
      if (same (a->f_wmclass, f_class) || same (a->f_wmclass, f_instance))
        return g_app_info_get_icon (a->info);
      if (!weak && (same (a->f_idbase, f_class) || same (a->f_idbase, f_instance) ||
                    same (a->f_exec, f_instance) || same (a->f_exec, f_class)))
        weak = a;
    }
  return weak ? g_app_info_get_icon (weak->info) : NULL;
}

void
nut_apps_invalidate (void)
{
  dirty = TRUE;
}

void
nut_apps_shutdown (void)
{
  if (monitor)
    {
      g_signal_handlers_disconnect_by_func (monitor, on_changed, NULL);
      g_clear_object (&monitor);
    }
  g_clear_pointer (&apps, g_ptr_array_unref);
  dirty = TRUE;
}
