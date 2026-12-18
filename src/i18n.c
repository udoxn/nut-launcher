/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Per-plugin UI language override.
 *
 * gettext picks the language from $LANGUAGE (when the locale is not plain
 * "C"), re-reading it on every lookup; bumping _nl_msg_cat_cntr flushes its
 * cache. The plugin runs in its own process, so this only affects us. The
 * original value is restored in the environment of everything we launch, so
 * apps started from the launcher keep the user's normal language. */
#include "nut.h"
#include <locale.h>
#include <string.h>

extern int _nl_msg_cat_cntr; /* glibc / GNU gettext: catalog cache generation */

static gboolean saved;
static char *orig_language; /* NULL = was unset */
static char *orig_messages; /* LC_MESSAGES before we touched it */
static gboolean overridden;

void
nut_i18n_set_language (const char *lang)
{
  if (!saved)
    {
      orig_language = g_strdup (g_getenv ("LANGUAGE"));
      orig_messages = g_strdup (setlocale (LC_MESSAGES, NULL));
      saved = TRUE;
    }

  if (lang && *lang)
    {
      /* gettext ignores $LANGUAGE under the C locale (C.UTF-8 included),
       * so switch LC_MESSAGES to any real locale; $LANGUAGE then decides. */
      const char *cur = setlocale (LC_MESSAGES, NULL);
      if (!cur || g_str_has_prefix (cur, "C") || strcmp (cur, "POSIX") == 0)
        {
          char *upper = g_ascii_strup (lang, 2);
          char *native = g_strdup_printf ("%.2s_%s.UTF-8", lang, upper);
          const char *candidates[] = { native, "en_US.UTF-8", "en_GB.UTF-8", NULL };
          for (int i = 0; candidates[i]; i++)
            if (setlocale (LC_MESSAGES, candidates[i]))
              break;
          g_free (native);
          g_free (upper);
        }
      g_setenv ("LANGUAGE", lang, TRUE);
      overridden = TRUE;
    }
  else
    {
      if (orig_language)
        g_setenv ("LANGUAGE", orig_language, TRUE);
      else
        g_unsetenv ("LANGUAGE");
      if (orig_messages)
        setlocale (LC_MESSAGES, orig_messages);
      overridden = FALSE;
    }
  ++_nl_msg_cat_cntr;
}

/* Environment for child processes, with the user's own LANGUAGE. */
char **
nut_i18n_child_environ (void)
{
  char **env = g_get_environ ();
  if (!overridden)
    return env;
  if (orig_language)
    return g_environ_setenv (env, "LANGUAGE", orig_language, TRUE);
  return g_environ_unsetenv (env, "LANGUAGE");
}

void
nut_i18n_prepare_launch (GAppLaunchContext *ctx)
{
  if (!overridden || !ctx)
    return;
  if (orig_language)
    g_app_launch_context_setenv (ctx, "LANGUAGE", orig_language);
  else
    g_app_launch_context_unsetenv (ctx, "LANGUAGE");
}

/* Languages offered in the settings: "" (automatic), English, then every
 * translation built in (NUT_LINGUAS from po/LINGUAS). */
GPtrArray *
nut_i18n_languages (void)
{
  GPtrArray *a = g_ptr_array_new_with_free_func (g_free);
  g_ptr_array_add (a, g_strdup (""));
  g_ptr_array_add (a, g_strdup ("en"));
  char **codes = g_strsplit (NUT_LINGUAS, " ", -1);
  for (char **c = codes; *c; c++)
    if (**c && strcmp (*c, "en") != 0)
      g_ptr_array_add (a, g_strdup (*c));
  g_strfreev (codes);
  return a;
}

/* Language names are shown in their own language, never translated. */
const char *
nut_i18n_language_name (const char *code)
{
  static const struct { const char *code, *name; } names[] = {
    { "en", "English" }, { "ja", "日本語" }, { "de", "Deutsch" }, { "fr", "Français" },
    { "es", "Español" }, { "it", "Italiano" }, { "pt_BR", "Português (Brasil)" },
    { "ru", "Русский" }, { "zh_CN", "简体中文" }, { "zh_TW", "繁體中文" }, { "ko", "한국어" },
  };
  for (guint i = 0; i < G_N_ELEMENTS (names); i++)
    if (strcmp (names[i].code, code) == 0)
      return names[i].name;
  return code;
}
