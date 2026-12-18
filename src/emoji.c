/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Emoji search: "e smile", "e 笑", "e ハート". Enter copies the emoji.
 *
 * Data comes from what the system already has, nothing is bundled:
 *   1. IBus emoji dictionaries (ibus-data): names and keywords in the UI
 *      language, plus English keywords so both always match.
 *   2. Fallback: Unicode's emoji-test.txt (unicode-data), English names.
 * Loaded on first use and freed again after a while unused. */
#include "nut.h"
#include <string.h>

#define IBUS_DICT_DIR   "/usr/share/ibus/dicts"
#define EMOJI_TEST_FILE "/usr/share/unicode/emoji/emoji-test.txt"
#define UNLOAD_SECONDS  600
#define HISTORY_PREFIX  "emoji:"

typedef struct {
  char *emoji;
  char *name;      /* display name (UI language when available) */
  char *keys;      /* display keywords */
  char *f_name;
  char *f_name_en; /* folded English name when the UI is another language */
  char *f_keys;    /* folded keywords, all languages, as "|kw1|kw two|kw3|" */
  gboolean tone;   /* skin-tone variant */
} Emoji;

static GPtrArray *emojis;
static GHashTable *by_emoji;   /* emoji string -> Emoji* (borrowed) */
static char *loaded_lang;      /* language the data was loaded for */
static guint unload_source;

static void
emoji_free (gpointer p)
{
  Emoji *e = p;
  g_free (e->emoji);
  g_free (e->name);
  g_free (e->keys);
  g_free (e->f_name);
  g_free (e->f_name_en);
  g_free (e->f_keys);
  g_slice_free (Emoji, e);
}

static gboolean
has_skin_tone (const char *s)
{
  for (const char *p = s; *p; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      if (c >= 0x1F3FB && c <= 0x1F3FF)
        return TRUE;
    }
  return FALSE;
}

static Emoji *
get_or_add (const char *emoji)
{
  Emoji *e = g_hash_table_lookup (by_emoji, emoji);
  if (e)
    return e;
  e = g_slice_new0 (Emoji);
  e->emoji = g_strdup (emoji);
  e->tone = has_skin_tone (emoji);
  g_ptr_array_add (emojis, e);
  g_hash_table_insert (by_emoji, e->emoji, e);
  return e;
}

static void
append_keys (Emoji *e, const char *text)
{
  /* '|' keeps multi-word keywords ("fire engine") intact for exact matching */
  char *f = nut_fold (text);
  char *joined = e->f_keys ? g_strconcat (e->f_keys, f, "|", NULL) : g_strconcat ("|", f, "|", NULL);
  g_free (e->f_keys);
  g_free (f);
  e->f_keys = joined;
}

/* IBus dict: GVariant (sqv) = magic, version, av of
 *   (s type, a{sv}, s emoji, u n, s annotation × n, s description, s category) */
static gboolean
load_ibus (const char *path, gboolean primary)
{
  char *data;
  gsize len;
  if (!g_file_get_contents (path, &data, &len, NULL))
    return FALSE;

  GVariant *root = g_variant_new_from_data (G_VARIANT_TYPE ("(sqv)"), data, len, FALSE, g_free, data);
  const char *magic = NULL;
  GVariant *list = NULL;
  gboolean ok = FALSE;
  {
      g_variant_get (root, "(&sq@v)", &magic, NULL, &list);
      GVariant *arr = list ? g_variant_get_variant (list) : NULL;
      if (g_strcmp0 (magic, "IBusEmojiData") == 0 && arr && g_variant_is_of_type (arr, G_VARIANT_TYPE ("av")))
        {
          gsize n = g_variant_n_children (arr);
          for (gsize i = 0; i < n; i++)
            {
              GVariant *boxed = g_variant_get_child_value (arr, i);
              GVariant *ent = g_variant_get_variant (boxed);
              gsize nc = g_variant_n_children (ent);
              if (nc >= 6 && g_variant_is_of_type (ent, G_VARIANT_TYPE_TUPLE))
                {
                  GVariant *v_emoji = g_variant_get_child_value (ent, 2);
                  GVariant *v_n = g_variant_get_child_value (ent, 3);
                  if (g_variant_is_of_type (v_emoji, G_VARIANT_TYPE_STRING) &&
                      g_variant_is_of_type (v_n, G_VARIANT_TYPE_UINT32))
                    {
                      guint32 na = g_variant_get_uint32 (v_n);
                      if (4 + (gsize) na + 1 < nc)
                        {
                          Emoji *e = get_or_add (g_variant_get_string (v_emoji, NULL));
                          GVariant *d = g_variant_get_child_value (ent, 4 + na);
                          const char *dname = g_variant_is_of_type (d, G_VARIANT_TYPE_STRING)
                                              ? g_variant_get_string (d, NULL) : "";
                          /* shown under the name: a few keywords, not repeating the name */
                          GString *disp = g_string_new (NULL);
                          int shown = 0;
                          for (guint32 k = 0; k < na; k++)
                            {
                              GVariant *a = g_variant_get_child_value (ent, 4 + k);
                              if (g_variant_is_of_type (a, G_VARIANT_TYPE_STRING))
                                {
                                  const char *s = g_variant_get_string (a, NULL);
                                  append_keys (e, s);
                                  if (primary && shown < 6 && strcmp (s, dname) != 0 && !strstr (disp->str, s))
                                    {
                                      g_string_append_printf (disp, disp->len ? " · %s" : "%s", s);
                                      shown++;
                                    }
                                }
                              g_variant_unref (a);
                            }
                          if (g_variant_is_of_type (d, G_VARIANT_TYPE_STRING))
                            {
                              const char *desc = g_variant_get_string (d, NULL);
                              if (primary || !e->name)
                                {
                                  g_free (e->name);
                                  e->name = g_strdup (desc);
                                  g_free (e->f_name);
                                  e->f_name = nut_fold (desc);
                                }
                              else
                                {
                                  append_keys (e, desc); /* English name as a keyword */
                                  g_free (e->f_name_en);
                                  e->f_name_en = nut_fold (desc);
                                }
                            }
                          g_variant_unref (d);
                          if (primary || !e->keys)
                            {
                              g_free (e->keys);
                              e->keys = g_string_free (disp, FALSE);
                            }
                          else
                            g_string_free (disp, TRUE);
                        }
                    }
                  g_variant_unref (v_emoji);
                  g_variant_unref (v_n);
                }
              g_variant_unref (ent);
              g_variant_unref (boxed);
            }
          ok = n > 0;
        }
      if (arr)
        g_variant_unref (arr);
      if (list)
        g_variant_unref (list);
    }
  g_variant_unref (root);
  return ok;
}

/* "1F600 ; fully-qualified # 😀 E1.0 grinning face" */
static gboolean
load_emoji_test (void)
{
  char *data;
  if (!g_file_get_contents (EMOJI_TEST_FILE, &data, NULL, NULL))
    return FALSE;
  char **lines = g_strsplit (data, "\n", -1);
  g_free (data);
  for (char **l = lines; *l; l++)
    {
      if (!strstr (*l, "; fully-qualified"))
        continue;
      const char *hash = strchr (*l, '#');
      if (!hash)
        continue;
      char **f = g_strsplit (g_strstrip ((char *) hash + 1), " ", 3); /* emoji, E1.0, name */
      if (g_strv_length (f) == 3)
        {
          Emoji *e = get_or_add (f[0]);
          if (!e->name)
            {
              e->name = g_strdup (f[2]);
              e->f_name = nut_fold (f[2]);
              e->keys = g_strdup ("");
              e->f_keys = g_strdup ("|");
            }
        }
      g_strfreev (f);
    }
  g_strfreev (lines);
  return emojis->len > 0;
}

static void
unload (void)
{
  g_clear_pointer (&emojis, g_ptr_array_unref);
  g_clear_pointer (&by_emoji, g_hash_table_destroy);
  g_clear_pointer (&loaded_lang, g_free);
}

static gboolean
on_unload_timeout (gpointer u)
{
  unload_source = 0;
  unload ();
  return G_SOURCE_REMOVE;
}

/* the dictionary for the current UI language, e.g. "ja" -> emoji-ja.dict */
static char *
dict_for_language (char **lang_out)
{
  const char *const *names = g_get_language_names ();
  for (int i = 0; names[i]; i++)
    {
      if (strchr (names[i], '.') || strchr (names[i], '@') || strcmp (names[i], "C") == 0)
        continue;
      char *p = g_strdup_printf (IBUS_DICT_DIR "/emoji-%s.dict", names[i]);
      if (g_file_test (p, G_FILE_TEST_EXISTS))
        {
          *lang_out = g_strdup (names[i]);
          return p;
        }
      g_free (p);
    }
  *lang_out = g_strdup ("en");
  return g_strdup (IBUS_DICT_DIR "/emoji-en.dict");
}

static void
ensure_loaded (void)
{
  char *lang = NULL;
  char *path = dict_for_language (&lang);

  if (emojis && g_strcmp0 (lang, loaded_lang) != 0)
    unload (); /* UI language changed */

  if (!emojis)
    {
      emojis = g_ptr_array_new_with_free_func (emoji_free);
      by_emoji = g_hash_table_new (g_str_hash, g_str_equal);
      gboolean ok = load_ibus (path, TRUE);
      if (ok && strcmp (lang, "en") != 0)
        load_ibus (IBUS_DICT_DIR "/emoji-en.dict", FALSE);
      if (!ok)
        load_emoji_test ();
      /* drop entries without a name (e.g. only in the secondary dict) */
      for (guint i = emojis->len; i-- > 0;)
        {
          Emoji *e = emojis->pdata[i];
          if (!e->name)
            {
              g_hash_table_remove (by_emoji, e->emoji);
              g_ptr_array_remove_index (emojis, i);
            }
          else if (!e->f_keys)
            e->f_keys = g_strdup ("|");
        }
      loaded_lang = g_strdup (lang);
    }
  g_free (lang);
  g_free (path);

  /* free the data again if it is not used for a while */
  if (unload_source)
    g_source_remove (unload_source);
  unload_source = g_timeout_add_seconds (UNLOAD_SECONDS, on_unload_timeout, NULL);
}

static NutResult *
make_result (Emoji *e, int score)
{
  NutResult *r = nut_result_new (NUT_KIND_EMOJI, score, e->name, e->keys, NULL, e->emoji);
  return r;
}

static int
cmp_score (gconstpointer a, gconstpointer b)
{
  const NutResult *x = *(NutResult **) a, *y = *(NutResult **) b;
  return y->score - x->score;
}

void
nut_emoji_search (const char *needle, GPtrArray *out, int max)
{
  ensure_loaded ();
  if (!emojis || emojis->len == 0)
    {
      g_ptr_array_add (out, nut_result_new (NUT_KIND_EMOJI, 0,
                                            _("No emoji data found (install ibus-data or unicode-data)"),
                                            NULL, NULL, NULL));
      return;
    }

  GPtrArray *hits = g_ptr_array_new_with_free_func (nut_result_free);

  if (!*needle)
    {
      /* most used first */
      GPtrArray *top = nut_history_top (HISTORY_PREFIX, max);
      for (guint i = 0; i < top->len; i++)
        {
          Emoji *e = g_hash_table_lookup (by_emoji, (char *) top->pdata[i] + strlen (HISTORY_PREFIX));
          if (e)
            g_ptr_array_add (hits, make_result (e, 1000 - i));
        }
      g_ptr_array_unref (top);
      if (hits->len == 0)
        g_ptr_array_add (hits, nut_result_new (NUT_KIND_EMOJI, 0, _("Type a name or keyword, e.g. e smile"),
                                               _("Frequently used emoji will be listed here"), NULL, NULL));
    }
  else
    {
      char *exact = g_strconcat ("|", needle, "|", NULL);
      for (guint i = 0; i < emojis->len; i++)
        {
          Emoji *e = emojis->pdata[i];
          int s = MAX (nut_match (e->f_name, needle, FALSE), nut_match (e->f_keys, needle, FALSE) * 90 / 100);
          if (e->f_name_en)
            s = MAX (s, nut_match (e->f_name_en, needle, FALSE));
          /* a keyword that is exactly the query; among those, emoji with
           * fewer keywords are the more specific match ("fire" -> 🔥) */
          if (s < 1000 && strstr (e->f_keys, exact))
            s = MAX (s, 980 - (int) MIN (strlen (e->f_keys) / 20, 60));
          if (s <= 0)
            continue;
          char *key = g_strconcat (HISTORY_PREFIX, e->emoji, NULL);
          s += nut_history_boost (key);
          g_free (key);
          if (e->tone)
            s -= 300; /* base emoji before its skin-tone variants */
          g_ptr_array_add (hits, make_result (e, s));
        }
      g_free (exact);
      g_ptr_array_sort (hits, cmp_score); /* stable: ties keep Unicode order */
    }

  for (guint i = 0; i < hits->len && (int) i < max; i++)
    {
      g_ptr_array_add (out, hits->pdata[i]);
      hits->pdata[i] = NULL;
    }
  g_ptr_array_unref (hits);
}

void
nut_emoji_used (const char *emoji)
{
  char *key = g_strconcat (HISTORY_PREFIX, emoji, NULL);
  nut_history_bump (key);
  g_free (key);
}

void
nut_emoji_shutdown (void)
{
  if (unload_source)
    g_source_remove (unload_source);
  unload_source = 0;
  unload ();
}
