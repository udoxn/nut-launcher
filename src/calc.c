/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Tiny recursive-descent calculator: + - * / % ^ ( ) and common functions. */
#include "nut.h"
#include <math.h>
#include <string.h>

typedef struct {
  const char *p;
  gboolean err;
  int ops; /* operators / functions seen: a bare number is not a calculation */
  int depth; /* recursion guard: pasted "((((..." must not overflow the stack */
} P;

#define MAX_DEPTH 200

static double expr (P *s);

static void
ws (P *s)
{
  while (*s->p == ' ' || *s->p == '\t')
    s->p++;
}

static gboolean
eat (P *s, const char *tok)
{
  ws (s);
  size_t n = strlen (tok);
  if (strncmp (s->p, tok, n) == 0)
    {
      s->p += n;
      return TRUE;
    }
  return FALSE;
}

static const struct { const char *name; double (*fn) (double); } funcs[] = {
  { "sqrt", sqrt }, { "sin", sin },   { "cos", cos },  { "tan", tan },
  { "asin", asin }, { "acos", acos }, { "atan", atan }, { "log", log10 },
  { "ln", log },    { "exp", exp },   { "abs", fabs },  { "floor", floor },
  { "ceil", ceil }, { "round", round },
};

static double primary_ (P *s);

static double
primary (P *s)
{
  if (++s->depth > MAX_DEPTH)
    {
      s->err = TRUE;
      s->depth--;
      return 0;
    }
  double v = primary_ (s);
  s->depth--;
  return v;
}

static double
primary_ (P *s)
{
  ws (s);
  if (eat (s, "("))
    {
      double v = expr (s);
      if (!eat (s, ")"))
        s->err = TRUE;
      return v;
    }
  if (g_ascii_isdigit (*s->p) || *s->p == '.')
    {
      char *end;
      double v = g_ascii_strtod (s->p, &end);
      if (end == s->p)
        {
          s->err = TRUE;
          return 0;
        }
      s->p = end;
      return v;
    }
  if (g_ascii_isalpha (*s->p))
    {
      const char *b = s->p;
      while (g_ascii_isalpha (*s->p))
        s->p++;
      size_t n = s->p - b;
      if (n == 2 && strncmp (b, "pi", 2) == 0)
        return G_PI;
      if (n == 1 && *b == 'e')
        return G_E;
      for (guint i = 0; i < G_N_ELEMENTS (funcs); i++)
        if (strlen (funcs[i].name) == n && strncmp (b, funcs[i].name, n) == 0)
          {
            s->ops++;
            double a = primary (s);
            return funcs[i].fn (a);
          }
      s->err = TRUE;
      return 0;
    }
  s->err = TRUE;
  return 0;
}

static double unary (P *s);

static double
power (P *s)
{
  double v = primary (s);
  if (s->err)
    return v;
  if (eat (s, "^") || eat (s, "**"))
    {
      s->ops++;
      return pow (v, unary (s)); /* right associative, allows 2^-1 */
    }
  return v;
}

static double
unary (P *s)
{
  if (s->err)
    return 0;
  if (++s->depth > MAX_DEPTH)
    {
      s->err = TRUE;
      s->depth--;
      return 0;
    }
  double v;
  if (eat (s, "-"))
    v = -unary (s);
  else if (eat (s, "+"))
    v = unary (s);
  else
    v = power (s);
  s->depth--;
  return v;
}

static double
term (P *s)
{
  double v = unary (s);
  for (;;)
    {
      ws (s);
      if (s->p[0] == '*' && s->p[1] != '*')
        {
          s->p++;
          s->ops++;
          v *= unary (s);
        }
      else if (eat (s, "/"))
        {
          s->ops++;
          v /= unary (s);
        }
      else if (eat (s, "%"))
        {
          s->ops++;
          v = fmod (v, unary (s));
        }
      else
        return v;
    }
}

static double
expr (P *s)
{
  double v = term (s);
  for (;;)
    {
      if (eat (s, "+"))
        {
          s->ops++;
          v += term (s);
        }
      else if (eat (s, "-"))
        {
          s->ops++;
          v -= term (s);
        }
      else
        return v;
    }
}

gboolean
nut_calc_eval (const char *in, double *out)
{
  if (!in)
    return FALSE;

  /* Normalise some common alternative symbols. Input is already NFKC folded,
   * so full-width digits/operators have become ASCII. */
  GString *b = g_string_new (NULL);
  for (const char *p = in; *p; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      if (c == 0x00D7) /* × */
        g_string_append_c (b, '*');
      else if (c == 0x00F7) /* ÷ */
        g_string_append_c (b, '/');
      else if (c == ',') /* thousands separator */
        continue;
      else if (c >= 0x80)
        {
          g_string_free (b, TRUE);
          return FALSE;
        }
      else
        g_string_append_c (b, (char) c);
    }

  gboolean forced = b->str[0] == '=';
  P s = { forced ? b->str + 1 : b->str, FALSE, 0, 0 };
  double v = expr (&s);
  ws (&s);
  gboolean ok = !s.err && *s.p == '\0' && (s.ops > 0 || forced) && !isnan (v);
  g_string_free (b, TRUE);
  if (ok)
    *out = v;
  return ok;
}

char *
nut_calc_format (double v)
{
  if (isinf (v))
    return g_strdup (v > 0 ? "∞" : "-∞");
  if (v == 0)
    v = 0; /* drop negative zero */
  char buf[G_ASCII_DTOSTR_BUF_SIZE];
  if (fabs (v) < 1e15 && v == floor (v))
    return g_strdup_printf ("%.0f", v);
  g_ascii_formatd (buf, sizeof buf, "%.12g", v);
  return g_strdup (buf);
}
