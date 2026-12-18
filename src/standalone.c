/* Standalone test harness: run the launcher without the panel.
 *   nut-launcher-test            show the window, quit with Ctrl+C
 *   nut-launcher-test -q TEXT    print search results and exit (benchmark) */
#include "nut.h"
#include <stdio.h>

int
main (int argc, char **argv)
{
  gtk_init (&argc, &argv);
  NutLauncher *l = nut_launcher_new ();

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
          nut_apps_search (needle, res);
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
      nut_launcher_set_text (l, argv[2]);
    }
  gtk_main ();
  return 0;
}
