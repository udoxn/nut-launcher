/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Fuzz target for everything typed text goes through: calculator, timer
 * parser, nut_fold and nut_match. Built by `make fuzz`.
 *
 * With clang this is a plain libFuzzer target. With gcc (NUT_FUZZ_DRIVER) a
 * small driver below generates inputs itself: expression-like token soup,
 * mutations of the seed corpus, deep repetitions and random bytes. On a
 * crash the input is saved as build/fuzz-crash-*; replay with
 *   build/fuzz-parsers build/fuzz-crash-XXXX */
#include "nut.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size);

int
LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
  char *s = g_strndup ((const char *) data, size); /* stops at an embedded NUL */

  /* the launcher folds the query, but the timer gets the raw argument */
  char *f = nut_fold (s);
  g_assert (g_utf8_validate (f, -1, NULL));

  double v;
  if (nut_calc_eval (f, &v))
    {
      g_assert (!isnan (v));
      g_free (nut_calc_format (v));
    }
  if (g_utf8_validate (s, -1, NULL) && nut_calc_eval (s, &v))
    g_free (nut_calc_format (v));

  if (g_utf8_validate (s, -1, NULL)) /* GtkEntry text is always valid UTF-8 */
    {
      gint64 end, total;
      char *label = NULL;
      if (nut_timer_parse (s, &end, &total, &label))
        {
          g_assert (total > 0 && total <= (gint64) 7 * 24 * 3600 * G_USEC_PER_SEC);
          g_assert (label && g_utf8_validate (label, -1, NULL));
          g_free (nut_timer_format_remaining (total));
        }
      g_free (label);
    }

  nut_is_url (s);
  if (g_utf8_validate (s, -1, NULL))
    {
      GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
      nut_links_query (s, res); /* the built-in examples: no config file in a fresh HOME */
      nut_links_search (f, res);
      nut_links_list (s, res);
      g_ptr_array_unref (res);
    }

  /* matching in both directions, fuzzy on and off */
  static const char *hays[] = { "firefox web browser", "|fire|camp fire|", "てきすとえでぃた", "a" };
  for (guint i = 0; i < G_N_ELEMENTS (hays); i++)
    {
      int a = nut_match (hays[i], f, TRUE);
      int b = nut_match (hays[i], f, FALSE);
      g_assert (a >= 0 && a <= 1000 && b >= 0 && b <= a);
      int c = nut_match (f, "fi", TRUE);
      g_assert (c >= 0 && c <= 1000);
    }
  if (*f)
    g_assert (nut_match (f, f, TRUE) == 1000);

  g_free (f);
  g_free (s);
  return 0;
}

#ifdef NUT_FUZZ_DRIVER
/* ------------------------------------------------------ gcc-only driver */
#include <sanitizer/common_interface_defs.h>

static GString *current;

static void
save_crash (void)
{
  char *path = g_strdup_printf ("build/fuzz-crash-%u", g_str_hash (current->str));
  g_file_set_contents (path, current->str, current->len, NULL);
  fprintf (stderr, "\n==> crashing input (%zu bytes) saved to %s\n", current->len, path);
}

static const char *tokens[] = {
  "0", "1", "2", "9", "42", ".5", "1e3", "1.5", "99999999999999999999", "0.0000001",
  "+", "-", "*", "/", "%", "^", "**", "(", ")", " ", "  ", ",", "=", "×", "÷",
  "pi", "e", "sqrt", "sin", "cos", "tan", "asin", "acos", "atan", "log", "ln",
  "exp", "abs", "floor", "ceil", "round", "nan", "inf",
  "h", "m", "s", "min", "sec", "hour", "hours", "minutes", "seconds", "時間", "分", "秒",
  ":", "7:30", "23:59", "24:00", "-", "tea", "ラーメン",
  "１", "＋", "（", "）", "ｶ", "ア", "あ", "ß", "|", "\t", "\xff", "\xe3\x81", "\xcc\x81",
  "🔥", "👍🏽", "\xef\xbf\xbd",
};

static void
gen_tokens (GRand *r, GString *out)
{
  int n = g_rand_int_range (r, 1, 40);
  for (int i = 0; i < n; i++)
    g_string_append (out, tokens[g_rand_int_range (r, 0, G_N_ELEMENTS (tokens))]);
}

static void
gen_deep (GRand *r, GString *out)
{
  static const char *units[] = { "(", "-", "+", "sqrt ", "2^", "- (", "abs(" };
  const char *u = units[g_rand_int_range (r, 0, G_N_ELEMENTS (units))];
  /* up to what a GtkEntry holds (65535 characters), as in a big paste */
  int n = g_rand_int_range (r, 1, 65535 / (int) strlen (u));
  for (int i = 0; i < n; i++)
    g_string_append (out, u);
  g_string_append (out, "1");
  if (g_rand_boolean (r))
    for (int i = 0; i < n; i++)
      g_string_append_c (out, ')');
}

static void
mutate (GRand *r, GString *s)
{
  int n = g_rand_int_range (r, 1, 6);
  for (int k = 0; k < n; k++)
    {
      gsize pos = s->len ? g_rand_int_range (r, 0, s->len + 1) : 0;
      switch (g_rand_int_range (r, 0, 5))
        {
        case 0: /* insert a token */
          g_string_insert (s, pos, tokens[g_rand_int_range (r, 0, G_N_ELEMENTS (tokens))]);
          break;
        case 1: /* delete a range */
          if (s->len)
            {
              gsize at = MIN (pos, s->len - 1);
              gsize n = g_rand_int_range (r, 1, 4); /* not inside MIN(): evaluated twice */
              g_string_erase (s, at, MIN (n, s->len - at));
            }
          break;
        case 2: /* flip a byte */
          if (s->len)
            s->str[MIN (pos, s->len - 1)] ^= 1 << g_rand_int_range (r, 0, 8);
          break;
        case 3: /* random byte */
          g_string_insert_c (s, pos, (char) g_rand_int_range (r, 1, 256));
          break;
        default: /* duplicate a chunk */
          if (s->len && s->len < 2048)
            {
              gsize a = g_rand_int_range (r, 0, s->len);
              gsize l = g_rand_int_range (r, 1, MIN (16, s->len - a) + 1);
              char *chunk = g_strndup (s->str + a, l);
              g_string_insert (s, pos, chunk);
              g_free (chunk);
            }
        }
    }
}

static void
load_dir (const char *path, GPtrArray *corpus)
{
  GDir *d = g_dir_open (path, 0, NULL);
  if (!d)
    return;
  const char *name;
  while ((name = g_dir_read_name (d)))
    {
      char *p = g_build_filename (path, name, NULL), *c;
      gsize len;
      if (g_file_get_contents (p, &c, &len, NULL))
        g_ptr_array_add (corpus, g_string_new_len (c, len)), g_free (c);
      g_free (p);
    }
  g_dir_close (d);
}

static void
run (GString *s)
{
  LLVMFuzzerTestOneInput ((const uint8_t *) s->str, s->len);
}

int
main (int argc, char **argv)
{
  double seconds = 60;
  gsize max_len = 4096;
  GPtrArray *corpus = g_ptr_array_new ();
  current = g_string_new (NULL);
  __sanitizer_set_death_callback (save_crash);

  int replayed = 0;
  for (int i = 1; i < argc; i++)
    {
      if (g_str_has_prefix (argv[i], "-max_total_time="))
        seconds = g_ascii_strtod (argv[i] + 16, NULL);
      else if (g_str_has_prefix (argv[i], "-max_len="))
        max_len = g_ascii_strtoull (argv[i] + 9, NULL, 10);
      else if (g_file_test (argv[i], G_FILE_TEST_IS_DIR))
        load_dir (argv[i], corpus);
      else if (g_file_test (argv[i], G_FILE_TEST_IS_REGULAR))
        {
          char *c;
          gsize len;
          g_file_get_contents (argv[i], &c, &len, NULL);
          g_string_assign (current, "");
          g_string_append_len (current, c, len);
          g_free (c);
          run (current);
          fprintf (stderr, "%s: ok\n", argv[i]);
          replayed++;
        }
    }
  if (replayed)
    goto out;

  GRand *r = g_rand_new ();
  guint32 seed = g_rand_int (r);
  g_rand_set_seed (r, seed);
  fprintf (stderr, "fuzz: %u seeds, %.0f s, rng seed %u\n", corpus->len, seconds, seed);

  for (guint i = 0; i < corpus->len; i++)
    {
      g_string_assign (current, ((GString *) corpus->pdata[i])->str);
      run (current);
    }

  gint64 deadline = g_get_monotonic_time () + (gint64) (seconds * G_USEC_PER_SEC);
  guint64 iters = 0;
  while (g_get_monotonic_time () < deadline)
    for (int batch = 0; batch < 16; batch++, iters++)
      {
        g_string_truncate (current, 0);
        int kind = g_rand_int_range (r, 0, 100);
        if (kind < 40)
          gen_tokens (r, current);
        else if (kind < 85 && corpus->len)
          {
            g_string_append (current, ((GString *) corpus->pdata[g_rand_int_range (r, 0, corpus->len)])->str);
            mutate (r, current);
          }
        else if (kind < 88)
          gen_deep (r, current);
        else
          {
            int n = g_rand_int_range (r, 0, 64);
            for (int k = 0; k < n; k++)
              g_string_append_c (current, (char) g_rand_int_range (r, 1, 256));
          }
        /* deep nesting is meant to be long (a big paste); the rest is capped */
        if (current->len > max_len && !(kind >= 85 && kind < 88))
          g_string_truncate (current, max_len);
        run (current);
      }
  fprintf (stderr, "fuzz: %" G_GUINT64_FORMAT " inputs, no crashes\n", iters);
  g_rand_free (r);
out:
  for (guint i = 0; i < corpus->len; i++)
    g_string_free (corpus->pdata[i], TRUE);
  g_ptr_array_free (corpus, TRUE);
  g_string_free (current, TRUE);
  return 0;
}
#endif
