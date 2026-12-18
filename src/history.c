/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Launch frequency history, used to boost ranking. */
#include "nut.h"

static GHashTable *hist;
static char *hist_path;

void
nut_history_load (void)
{
  if (hist)
    return;
  hist = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  hist_path = g_build_filename (g_get_user_data_dir (), "nut-launcher", "usage.ini", NULL);

  GKeyFile *kf = g_key_file_new ();
  if (g_key_file_load_from_file (kf, hist_path, G_KEY_FILE_NONE, NULL))
    {
      gsize n = 0;
      char **keys = g_key_file_get_keys (kf, "usage", &n, NULL);
      for (gsize i = 0; i < n; i++)
        {
          int c = g_key_file_get_integer (kf, "usage", keys[i], NULL);
          if (c > 0)
            g_hash_table_replace (hist, g_strdup (keys[i]), GINT_TO_POINTER (c));
        }
      g_strfreev (keys);
    }
  g_key_file_unref (kf);
}

int
nut_history_boost (const char *key)
{
  if (!hist || !key)
    return 0;
  int c = GPOINTER_TO_INT (g_hash_table_lookup (hist, key));
  return MIN (c * 20, 300);
}

void
nut_history_bump (const char *key)
{
  if (!key)
    return;
  nut_history_load ();
  int c = GPOINTER_TO_INT (g_hash_table_lookup (hist, key));
  g_hash_table_replace (hist, g_strdup (key), GINT_TO_POINTER (MIN (c + 1, 1000)));

  GKeyFile *kf = g_key_file_new ();
  GHashTableIter it;
  gpointer k, v;
  g_hash_table_iter_init (&it, hist);
  while (g_hash_table_iter_next (&it, &k, &v))
    g_key_file_set_integer (kf, "usage", k, GPOINTER_TO_INT (v));

  char *dir = g_path_get_dirname (hist_path);
  g_mkdir_with_parents (dir, 0700);
  g_free (dir);
  g_key_file_save_to_file (kf, hist_path, NULL);
  g_key_file_unref (kf);
}
