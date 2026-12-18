/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
#include "nut.h"
#include <string.h>

NutResult *
nut_result_new (NutKind kind, int score, const char *title,
                const char *subtitle, GIcon *icon, const char *data)
{
  NutResult *r = g_slice_new0 (NutResult);
  r->kind = kind;
  r->score = score;
  r->title = g_strdup (title);
  r->subtitle = g_strdup (subtitle);
  r->icon = icon ? g_object_ref (icon) : NULL;
  r->data = g_strdup (data);
  return r;
}

void
nut_result_free (gpointer p)
{
  NutResult *r = p;
  if (!r)
    return;
  g_free (r->title);
  g_free (r->subtitle);
  g_free (r->data);
  g_clear_object (&r->icon);
  g_clear_object (&r->app);
  g_slice_free (NutResult, r);
}

char *
nut_fold (const char *s)
{
  if (!s)
    return g_strdup ("");
  if (!g_utf8_validate (s, -1, NULL))
    {
      char *v = g_utf8_make_valid (s, -1);
      char *r = nut_fold (v);
      g_free (v);
      return r;
    }

  /* fast path: pure ASCII */
  gboolean ascii = TRUE;
  for (const char *p = s; *p; p++)
    if ((guchar) *p >= 0x80)
      {
        ascii = FALSE;
        break;
      }
  if (ascii)
    return g_ascii_strdown (s, -1);

  char *norm = g_utf8_normalize (s, -1, G_NORMALIZE_ALL_COMPOSE); /* NFKC */
  char *cf = g_utf8_casefold (norm ? norm : s, -1);
  g_free (norm);

  GString *out = g_string_sized_new (strlen (cf));
  for (const char *p = cf; *p; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      if (c >= 0x30A1 && c <= 0x30F6) /* katakana -> hiragana */
        c -= 0x60;
      g_string_append_unichar (out, c);
    }
  g_free (cf);
  return g_string_free (out, FALSE);
}

static inline gboolean
is_sep (char c)
{
  return c == ' ' || c == '-' || c == '_' || c == '.' || c == '/' || c == '(' || c == '|';
}

int
nut_match (const char *hay, const char *needle, gboolean fuzzy)
{
  if (!hay || !needle || !*needle || !*hay)
    return 0;

  size_t nlen = strlen (needle);
  size_t hlen = strlen (hay);

  if (nlen > hlen)
    return 0;

  if (strncmp (hay, needle, nlen) == 0)
    return nlen == hlen ? 1000 : 900 - (int) MIN (hlen - nlen, 100);

  const char *first = strstr (hay, needle);
  if (first && nlen == 1 && (guchar) needle[0] < 0x80)
    {
      /* a single latin letter only matches at word starts */
      for (const char *p = first; p; p = strchr (p + 1, needle[0]))
        if (is_sep (p[-1]))
          return 750 - (int) MIN (p - hay, 100);
      return 0;
    }
  if (first)
    {
      for (const char *p = first; p; p = strstr (p + 1, needle))
        if (is_sep (p[-1]))
          return 750 - (int) MIN (p - hay, 100);
      return 550 - (int) MIN (first - hay, 100);
    }

  if (!fuzzy || nlen < 2)
    return 0;

  /* subsequence match, by code point; reward word-start hits */
  const char *h = hay, *n = needle;
  int bonus = 0, gaps = 0;
  gboolean prev_hit = FALSE;
  while (*h && *n)
    {
      gunichar hc = g_utf8_get_char (h);
      gunichar nc = g_utf8_get_char (n);
      if (hc == nc)
        {
          if (h == hay || is_sep (h[-1]))
            bonus += 25;
          else if (prev_hit)
            bonus += 10;
          prev_hit = TRUE;
          n = g_utf8_next_char (n);
        }
      else
        {
          prev_hit = FALSE;
          gaps++;
        }
      h = g_utf8_next_char (h);
    }
  if (*n)
    return 0;
  return CLAMP (250 + bonus - gaps * 4, 60, 450);
}
