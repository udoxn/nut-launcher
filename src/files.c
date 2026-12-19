/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* File provider: in-memory index of $HOME built on a worker thread, plus
 * direct path completion for queries starting with '/' or '~'. */
#include "nut.h"
#include <dirent.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_DEPTH    8
#define MAX_ENTRIES  200000
#define STALE_USEC   (15 * 60 * G_USEC_PER_SEC)

typedef struct {
  const char *path;  /* relative to root */
  const char *fbase; /* folded basename */
  guint8 is_dir;
  guint8 depth;
} Entry;

typedef struct {
  GStringChunk *chunk;
  GArray *entries;   /* Entry */
  char *root;
} Index;

static Index *index_cur;
static gboolean enabled = TRUE;
static gboolean building;
static gint64 built_at;
static GCancellable *build_cancel;

static const char *skip_dirs[] = {
  "node_modules", "__pycache__", "venv", "site-packages", "snap", "vendor", NULL
};

static void
index_free (Index *ix)
{
  if (!ix)
    return;
  g_string_chunk_free (ix->chunk);
  g_array_unref (ix->entries);
  g_free (ix->root);
  g_free (ix);
}

static void
walk (Index *ix, GString *abs, gsize root_len, int depth, GCancellable *c)
{
  if (depth > MAX_DEPTH || ix->entries->len >= MAX_ENTRIES || g_cancellable_is_cancelled (c))
    return;

  DIR *d = opendir (abs->str);
  if (!d)
    return;

  struct dirent *de;
  gsize base_len = abs->len;
  while ((de = readdir (d)) && ix->entries->len < MAX_ENTRIES)
    {
      const char *n = de->d_name;
      if (n[0] == '.')
        continue; /* hidden, ".", ".." */

      g_string_truncate (abs, base_len);
      g_string_append_c (abs, '/');
      g_string_append (abs, n);

      gboolean is_dir = FALSE;
      if (de->d_type == DT_DIR)
        is_dir = TRUE;
      else if (de->d_type == DT_UNKNOWN)
        {
          struct stat st;
          if (lstat (abs->str, &st) == 0)
            is_dir = S_ISDIR (st.st_mode);
        }
      /* symlinks are indexed as entries but never followed (no loops) */

      if (is_dir && g_strv_contains (skip_dirs, n))
        continue;

      char *fb = nut_fold (n);
      Entry e = {
        .path = g_string_chunk_insert (ix->chunk, abs->str + root_len + 1),
        .fbase = g_string_chunk_insert_const (ix->chunk, fb),
        .is_dir = is_dir,
        .depth = (guint8) depth,
      };
      g_free (fb);
      g_array_append_val (ix->entries, e);

      if (is_dir)
        walk (ix, abs, root_len, depth + 1, c);
    }
  g_string_truncate (abs, base_len);
  closedir (d);
}

static void
build_thread (GTask *task, gpointer src, gpointer data, GCancellable *c)
{
  Index *ix = g_new0 (Index, 1);
  ix->chunk = g_string_chunk_new (1 << 16);
  ix->entries = g_array_sized_new (FALSE, FALSE, sizeof (Entry), 8192);
  ix->root = g_strdup (g_get_home_dir ());

  GString *abs = g_string_new (ix->root);
  walk (ix, abs, abs->len, 0, c);
  g_string_free (abs, TRUE);

  if (g_cancellable_is_cancelled (c))
    {
      index_free (ix);
      g_task_return_pointer (task, NULL, NULL);
      return;
    }
  g_task_return_pointer (task, ix, (GDestroyNotify) index_free);
}

static void
build_done (GObject *src, GAsyncResult *res, gpointer data)
{
  Index *ix = g_task_propagate_pointer (G_TASK (res), NULL);
  building = FALSE;
  g_clear_object (&build_cancel);
  if (!ix)
    return;
  if (!enabled)
    {
      index_free (ix);
      return;
    }
  index_free (index_cur);
  index_cur = ix;
  built_at = g_get_monotonic_time ();
}

void
nut_files_refresh (gboolean force)
{
  if (!enabled || building)
    return;
  if (!force && index_cur && g_get_monotonic_time () - built_at < STALE_USEC)
    return;

  building = TRUE;
  build_cancel = g_cancellable_new ();
  GTask *t = g_task_new (NULL, build_cancel, build_done, NULL);
  g_task_set_priority (t, G_PRIORITY_LOW);
  g_task_run_in_thread (t, build_thread);
  g_object_unref (t);
}

void
nut_files_set_enabled (gboolean e)
{
  enabled = e;
  if (!e)
    {
      if (build_cancel)
        g_cancellable_cancel (build_cancel);
      g_clear_pointer (&index_cur, index_free);
    }
}

void
nut_files_shutdown (void)
{
  nut_files_set_enabled (FALSE);
}

/* keep the best `max` results */
static void
push_top (NutResult **top, int *n, int max, NutResult *r)
{
  if (*n < max)
    {
      top[(*n)++] = r;
      return;
    }
  int worst = 0;
  for (int i = 1; i < *n; i++)
    if (top[i]->score < top[worst]->score)
      worst = i;
  if (r->score > top[worst]->score)
    {
      nut_result_free (top[worst]);
      top[worst] = r;
    }
  else
    nut_result_free (r);
}

static GIcon *
icon_for (const char *name, gboolean is_dir)
{
  if (is_dir)
    return g_themed_icon_new ("folder");
  char *ct = g_content_type_guess (name, NULL, 0, NULL);
  GIcon *ic = g_content_type_get_icon (ct);
  g_free (ct);
  return ic;
}

static NutResult *
make_file_result (const char *abs_path, const char *display_dir, int score, gboolean is_dir)
{
  /* names may not be valid UTF-8; show a repaired one, keep the path as is */
  char *base = g_filename_display_basename (abs_path);
  GIcon *ic = icon_for (base, is_dir);
  NutResult *r = nut_result_new (is_dir ? NUT_KIND_DIR : NUT_KIND_FILE, score,
                                 base, display_dir, ic, abs_path);
  g_object_unref (ic);
  g_free (base);
  return r;
}

static char *
tilde (const char *abs)
{
  const char *home = g_get_home_dir ();
  size_t hl = strlen (home);
  if (strncmp (abs, home, hl) == 0 && (abs[hl] == '/' || abs[hl] == '\0'))
    {
      char *rest = g_filename_display_name (abs + hl);
      char *r = g_strconcat ("~", rest, NULL);
      g_free (rest);
      return r;
    }
  return g_filename_display_name (abs);
}

void
nut_files_search (const char *needle, GPtrArray *out, int max)
{
  if (!enabled || !index_cur || g_utf8_strlen (needle, -1) < 2 || max <= 0)
    return;

  NutResult **top = g_newa (NutResult *, max);
  int n = 0;
  int cutoff = 0;
  Entry *e = (Entry *) index_cur->entries->data;
  guint len = index_cur->entries->len;

  for (guint i = 0; i < len; i++)
    {
      int s = nut_match (e[i].fbase, needle, FALSE);
      if (s <= 0)
        continue;
      s = s - e[i].depth * 15 + (e[i].is_dir ? 20 : 0);
      if (n == max && s <= cutoff)
        continue;

      char *abs = g_build_filename (index_cur->root, e[i].path, NULL);
      char *dir = g_path_get_dirname (abs);
      char *disp = tilde (dir);
      push_top (top, &n, max, make_file_result (abs, disp, s, e[i].is_dir));
      g_free (disp);
      g_free (dir);
      g_free (abs);

      if (n == max)
        {
          cutoff = top[0]->score;
          for (int k = 1; k < n; k++)
            cutoff = MIN (cutoff, top[k]->score);
        }
    }
  for (int i = 0; i < n; i++)
    g_ptr_array_add (out, top[i]);
}

/* "~/doc" or "/usr/sh" style completion */
void
nut_files_path_search (const char *query, GPtrArray *out, int max)
{
  char *expanded;
  if (query[0] == '~')
    expanded = g_strconcat (g_get_home_dir (), query + 1, NULL);
  else
    expanded = g_strdup (query);

  char *dir, *prefix;
  size_t el = strlen (expanded);
  if (el > 0 && expanded[el - 1] == '/')
    {
      dir = g_strdup (expanded);
      prefix = g_strdup ("");
    }
  else
    {
      dir = g_path_get_dirname (expanded);
      prefix = g_path_get_basename (expanded);
    }

  /* exact path match first */
  struct stat st;
  if (*prefix && stat (expanded, &st) == 0)
    {
      char *d = g_path_get_dirname (expanded);
      char *disp = tilde (d);
      g_ptr_array_add (out, make_file_result (expanded, disp, 2000, S_ISDIR (st.st_mode)));
      g_free (disp);
      g_free (d);
      max--;
    }

  char *fprefix = nut_fold (prefix);
  gboolean show_hidden = prefix[0] == '.';
  DIR *d = opendir (dir);
  if (d)
    {
      NutResult **top = g_newa (NutResult *, MAX (max, 1));
      int n = 0;
      struct dirent *de;
      char *disp = tilde (dir);
      while ((de = readdir (d)))
        {
          const char *nm = de->d_name;
          if (!strcmp (nm, ".") || !strcmp (nm, ".."))
            continue;
          if (nm[0] == '.' && !show_hidden)
            continue;
          char *f = nut_fold (nm);
          int s = *fprefix ? nut_match (f, fprefix, FALSE) : 500;
          g_free (f);
          if (s <= 0 || (*prefix && strcmp (nm, prefix) == 0))
            continue;

          char *abs = g_build_filename (dir, nm, NULL);
          gboolean is_dir = de->d_type == DT_DIR;
          if (de->d_type == DT_UNKNOWN || de->d_type == DT_LNK)
            is_dir = g_file_test (abs, G_FILE_TEST_IS_DIR);
          s += is_dir ? 50 : 0;
          if (max > 0)
            push_top (top, &n, max, make_file_result (abs, disp, s, is_dir));
          g_free (abs);
        }
      closedir (d);
      g_free (disp);
      for (int i = 0; i < n; i++)
        g_ptr_array_add (out, top[i]);
    }

  g_free (fprefix);
  g_free (prefix);
  g_free (dir);
  g_free (expanded);
}

gboolean
nut_files_ready (void)
{
  return index_cur != NULL;
}
