/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Standalone test harness: run the launcher without the panel.
 *   nut-launcher-test            show the window, quit with Ctrl+C
 *   nut-launcher-test -q TEXT    print search results and exit (benchmark) */
#include "nut.h"
#include <stdio.h>
#include <stdlib.h>

int
main (int argc, char **argv)
{
  gtk_init (&argc, &argv); /* also calls setlocale () */
  /* NUT_LOCALEDIR lets the uninstalled build find po/locale */
  bindtextdomain (GETTEXT_PACKAGE, g_getenv ("NUT_LOCALEDIR") ? g_getenv ("NUT_LOCALEDIR") : LOCALEDIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  if (g_getenv ("NUT_UI_LANG"))  /* same override as the plugin's Language setting */
    nut_i18n_set_language (g_getenv ("NUT_UI_LANG"));
  NutLauncher *l = nut_launcher_new ();
  if (g_getenv ("NUT_THEME")) /* 0 automatic, 1 light, 2 dark */
    nut_launcher_set_theme (l, atoi (g_getenv ("NUT_THEME")));
  nut_clip_init ();
  nut_timer_init (nut_timerwin_update, NULL); /* windows at the top right */
  nut_timerwin_update (NULL);

  if (argc >= 3 && g_str_equal (argv[1], "-timer"))
    {
      /* -timer "<arg>" <run-seconds>: start a timer (arg may be "") and run */
      if (*argv[2])
        {
          char *d = g_strconcat ("new:", argv[2], NULL);
          g_print ("start: %s\n", nut_timer_activate (d) ? "ok" : "invalid");
          g_free (d);
        }
      gint64 until = g_get_monotonic_time () + atoi (argv[3]) * G_USEC_PER_SEC;
      while (g_get_monotonic_time () < until)
        {
          g_main_context_iteration (NULL, FALSE);
          g_usleep (20000);
          static gint64 last;
          if (g_get_monotonic_time () - last > G_USEC_PER_SEC)
            {
              last = g_get_monotonic_time ();
              GList *t = nut_timer_list ();
              char *st = t ? nut_timer_format_remaining (nut_timer_remaining (t->data)) : NULL;
              g_print ("count=%u next=%s\n", nut_timer_count (), st ? st : "-");
              g_free (st);
            }
        }
      return 0;
    }

  if (argc >= 3 && g_str_equal (argv[1], "-c"))
    {
      /* clipboard history: watch for N ms, then list what was recorded */
      gint64 until = g_get_monotonic_time () + atoi (argv[2]) * 1000;
      while (g_get_monotonic_time () < until)
        g_main_context_iteration (NULL, FALSE), g_usleep (5000);
      for (int pass = 0; pass < 2; pass++)
        {
          const char *q = pass ? (argc >= 4 ? argv[3] : "") : "";
          char *needle = nut_fold (q);
          GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
          nut_clip_search (needle, res, 9);
          g_print ("cb '%s' -> %u\n", q, res->len);
          for (guint k = 0; k < res->len; k++)
            {
              NutResult *r = res->pdata[k];
              g_print ("   %s  | %s\n", r->title, r->subtitle);
            }
          g_ptr_array_unref (res);
          g_free (needle);
        }
      return 0;
    }

  if (argc >= 3 && g_str_equal (argv[1], "-q"))
    {
      /* synchronous file index for benchmarking */
      nut_files_refresh (TRUE);
      gint64 t0 = g_get_monotonic_time ();
      while (!nut_files_ready ())
        g_main_context_iteration (NULL, TRUE);
      g_print ("index built in %.1f ms\n", (g_get_monotonic_time () - t0) / 1000.0);

      for (int i = 2; i < argc; i++)
        {
          char *needle = nut_fold (argv[i]);
          GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
          t0 = g_get_monotonic_time ();
          nut_windows_refresh (NULL);
          nut_apps_search (needle, res);
          nut_windows_search (needle, res);
          nut_files_search (needle, res, 6);
          double v;
          gboolean calc = nut_calc_eval (needle, &v);
          gint64 dt = g_get_monotonic_time () - t0;
          g_print ("query '%s' -> %u results in %.2f ms%s\n", argv[i], res->len, dt / 1000.0,
                   calc ? " (calc)" : "");
          if (calc)
            {
              char *s = nut_calc_format (v);
              g_print ("   = %s\n", s);
              g_free (s);
            }
          for (guint k = 0; k < res->len && k < 8; k++)
            {
              NutResult *r = res->pdata[k];
              g_print ("   [%d] %5d %s  (%s)\n", r->kind, r->score, r->title, r->subtitle ? r->subtitle : "");
            }
          g_ptr_array_unref (res);
          g_free (needle);
        }
      return 0;
    }

  nut_files_refresh (TRUE);
  nut_launcher_show (l);
  if (argc >= 3 && g_str_equal (argv[1], "-t"))
    {
      while (!nut_files_ready ())
        g_main_context_iteration (NULL, TRUE);
      /* delay so other processes can be driven meanwhile (e.g. clipboard tests) */
      gint64 until = g_get_monotonic_time () + (argc >= 4 ? atoi (argv[3]) : 0) * 1000;
      while (g_get_monotonic_time () < until)
        g_main_context_iteration (NULL, FALSE), g_usleep (10000);
      nut_launcher_set_text (l, argv[2]);
    }
  gtk_main ();
  return 0;
}
