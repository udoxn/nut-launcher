/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Quick links: user-defined keywords for searching a site or running a
 * command, e.g. "gh nut-launcher" or "man ls". %s in the target is replaced
 * with the words typed after the keyword (URL-escaped, or shell-quoted for
 * commands). Stored in ~/.config/nut-launcher/quicklinks.ini, re-read when
 * the file changes. */
#include "nut.h"
#include <string.h>
#include <sys/stat.h>

static GPtrArray *links;   /* NutLink* */
static char *store_path;
static char *store_stamp;   /* mtime, size and inode of what was read */

static void
link_free (gpointer p)
{
  NutLink *k = p;
  g_free (k->keyword);
  g_free (k->name);
  g_free (k->target);
  g_free (k);
}

NutLink *
nut_link_new (const char *keyword, const char *name, NutLinkType type, const char *target)
{
  NutLink *k = g_new0 (NutLink, 1);
  k->keyword = g_strdup (keyword ? keyword : "");
  k->name = g_strdup (name && *name ? name : k->keyword);
  k->type = CLAMP (type, NUT_LINK_URL, NUT_LINK_TERMINAL);
  k->target = g_strdup (target ? target : "");
  return k;
}

GPtrArray *
nut_links_new_array (void)
{
  return g_ptr_array_new_with_free_func (link_free);
}

static const char *
path (void)
{
  if (!store_path)
    store_path = g_build_filename (g_get_user_config_dir (), "nut-launcher", "quicklinks.ini", NULL);
  return store_path;
}

static const char *const type_names[] = { "url", "command", "terminal" };

static void
add_defaults (GPtrArray *a)
{
  gboolean ja = g_str_has_prefix (g_get_language_names ()[0], "ja");
  g_ptr_array_add (a, nut_link_new ("gh", "GitHub", NUT_LINK_URL, "https://github.com/search?q=%s"));
  g_ptr_array_add (a, nut_link_new ("yt", "YouTube", NUT_LINK_URL, "https://www.youtube.com/results?search_query=%s"));
  g_ptr_array_add (a, nut_link_new ("w", "Wikipedia", NUT_LINK_URL,
                                    ja ? "https://ja.wikipedia.org/w/index.php?search=%s"
                                       : "https://en.wikipedia.org/w/index.php?search=%s"));
  g_ptr_array_add (a, nut_link_new ("deb", _("Debian packages"), NUT_LINK_URL,
                                    "https://packages.debian.org/search?keywords=%s"));
  g_ptr_array_add (a, nut_link_new ("man", _("Manual page"), NUT_LINK_TERMINAL, "man %s"));
}

/* Re-reads the file if it changed; examples while there is none. */
static void
load (void)
{
  struct stat st;
  gboolean found = stat (path (), &st) == 0;
  /* the time alone can miss two quick saves; editors replace the file */
  char *stamp = found ? g_strdup_printf ("%lld.%ld %lld %llu", (long long) st.st_mtim.tv_sec, st.st_mtim.tv_nsec,
                                         (long long) st.st_size, (unsigned long long) st.st_ino)
                      : g_strdup ("none");
  if (links && g_strcmp0 (stamp, store_stamp) == 0)
    {
      g_free (stamp);
      return;
    }
  g_clear_pointer (&links, g_ptr_array_unref);
  links = nut_links_new_array ();
  g_free (store_stamp);
  store_stamp = stamp;
  if (!found)
    {
      add_defaults (links);
      return;
    }
  GKeyFile *kf = g_key_file_new ();
  if (g_key_file_load_from_file (kf, path (), G_KEY_FILE_NONE, NULL))
    {
      char **groups = g_key_file_get_groups (kf, NULL);
      for (char **g = groups; *g; g++)
        {
          char *name = g_key_file_get_string (kf, *g, "name", NULL);
          char *type = g_key_file_get_string (kf, *g, "type", NULL);
          char *target = g_key_file_get_string (kf, *g, "target", NULL);
          NutLinkType t = NUT_LINK_URL;
          for (guint i = 0; i < G_N_ELEMENTS (type_names); i++)
            if (g_strcmp0 (type, type_names[i]) == 0)
              t = i;
          if (target && *target && nut_link_keyword_ok (*g, NULL, NULL))
            g_ptr_array_add (links, nut_link_new (*g, name, t, target));
          g_free (name);
          g_free (type);
          g_free (target);
        }
      g_strfreev (groups);
    }
  g_key_file_unref (kf);
}

GPtrArray *
nut_links_get (void)
{
  load ();
  return links;
}

/* Saves `a` (NutLink*) as the new list; rows without keyword or target are
 * skipped. Returns FALSE if the file could not be written. */
gboolean
nut_links_save (GPtrArray *a)
{
  GKeyFile *kf = g_key_file_new ();
  for (guint i = 0; i < a->len; i++)
    {
      NutLink *k = a->pdata[i];
      if (!*k->target || !nut_link_keyword_ok (k->keyword, NULL, NULL))
        continue;
      g_key_file_set_string (kf, k->keyword, "name", k->name);
      g_key_file_set_string (kf, k->keyword, "type", type_names[k->type]);
      g_key_file_set_string (kf, k->keyword, "target", k->target);
    }
  char *dir = g_path_get_dirname (path ());
  g_mkdir_with_parents (dir, 0700);
  g_free (dir);
  gboolean ok = g_key_file_save_to_file (kf, path (), NULL);
  g_key_file_unref (kf);
  g_clear_pointer (&links, g_ptr_array_unref); /* re-read next time */
  return ok;
}

void
nut_links_shutdown (void)
{
  g_clear_pointer (&links, g_ptr_array_unref);
  g_clear_pointer (&store_path, g_free);
  g_clear_pointer (&store_stamp, g_free);
}

/* A keyword is one word that does not collide with the built-in commands.
 * `others` (may be NULL) are the other links, to refuse duplicates. On
 * failure *why (if given) explains it, translated. */
gboolean
nut_link_keyword_ok (const char *kw, GPtrArray *others, const char **why)
{
  static const char *reserved[] = { "t", "e", "cb", "timer", "emoji", "help", "links",
                                    "タイマー", "絵文字", "えもじ", "ヘルプ", "へるぷ", "リンク", NULL };
  const char *msg = NULL;
  if (!kw || !*kw)
    msg = _("Enter a keyword");
  else if (!g_utf8_validate (kw, -1, NULL) || strpbrk (kw, " \t\n[]=") || g_utf8_strlen (kw, -1) > 20)
    msg = _("A keyword is one word without spaces or [ ] =");
  else if (strchr ("?>/~=", kw[0]))
    msg = _("A keyword cannot start with ? > / ~ =");
  else
    {
      char *f = nut_fold (kw);
      for (int i = 0; reserved[i] && !msg; i++)
        {
          char *r = nut_fold (reserved[i]);
          if (strcmp (f, r) == 0)
            msg = _("This keyword is used by a built-in command");
          g_free (r);
        }
      for (guint i = 0; others && i < others->len && !msg; i++)
        {
          char *o = nut_fold (((NutLink *) others->pdata[i])->keyword);
          if (strcmp (f, o) == 0)
            msg = _("This keyword is already used");
          g_free (o);
        }
      g_free (f);
    }
  if (why)
    *why = msg;
  return msg == NULL;
}

gboolean
nut_link_takes_words (const NutLink *k)
{
  return strstr (k->target, "%s") != NULL;
}

/* The URL to open or the command line to run, with %s replaced by `words`. */
char *
nut_link_expand (const NutLink *k, const char *words)
{
  char *arg = k->type == NUT_LINK_URL ? g_uri_escape_string (words ? words : "", NULL, FALSE)
                                      : g_shell_quote (words ? words : "");
  GString *s = g_string_new (k->target);
  g_string_replace (s, "%s", arg, 0);
  g_free (arg);
  if (k->type == NUT_LINK_URL && !strstr (s->str, "://"))
    g_string_prepend (s, "https://");
  return g_string_free (s, FALSE);
}

/* result data: what Enter does, see the launcher's activate () */
static NutResult *
make_result (const NutLink *k, const char *words, int score)
{
  GIcon *ic = g_themed_icon_new_with_default_fallbacks (k->type == NUT_LINK_URL ? "web-browser"
                                                                                 : "utilities-terminal");
  char *title, *sub, *data;
  gboolean need = nut_link_takes_words (k);
  if (!words && need)
    {
      /* found by keyword or name: Enter puts "kw " into the box */
      title = g_strdup (k->name);
      sub = g_strdup_printf (_("Quick link · type “%s ” and then the words"), k->keyword);
      data = g_strconcat ("ins:", k->keyword, " ", NULL);
    }
  else if (need && !*words)
    {
      title = g_strdup (k->name);
      sub = g_strdup (_("Type the words to use"));
      data = NULL;
    }
  else
    {
      char *x = nut_link_expand (k, words ? words : "");
      if (k->type == NUT_LINK_URL)
        title = need ? g_strdup_printf (_("Search %s for “%s”"), k->name, words)
                     : g_strdup_printf (_("Open %s"), k->name);
      else
        title = g_strdup_printf (_("Run %s"), k->name);
      sub = k->type == NUT_LINK_TERMINAL ? g_strdup_printf (_("%s · in a terminal"), x) : g_strdup (x);
      /* "<how>:<keyword>\n<url or command>" */
      data = g_strconcat (k->type == NUT_LINK_URL ? "url:" : k->type == NUT_LINK_COMMAND ? "cmd:" : "term:",
                          k->keyword, "\n", x, NULL);
      g_free (x);
    }
  NutResult *r = nut_result_new (NUT_KIND_LINK, score, title, sub, ic, data);
  g_free (title);
  g_free (sub);
  g_free (data);
  g_object_unref (ic);
  return r;
}

static NutLink *
find (const char *word)
{
  load ();
  char *f = nut_fold (word);
  NutLink *found = NULL;
  for (guint i = 0; i < links->len && !found; i++)
    {
      char *k = nut_fold (((NutLink *) links->pdata[i])->keyword);
      if (strcmp (f, k) == 0)
        found = links->pdata[i];
      g_free (k);
    }
  g_free (f);
  return found;
}

/* "kw words" (or "kw " with the space): the link's own row. Returns FALSE
 * if the first word is no keyword. `input` is the box's text, unstripped. */
gboolean
nut_links_query (const char *input, GPtrArray *out)
{
  while (*input == ' ')
    input++;
  const char *sp = strchr (input, ' ');
  if (!sp)
    return FALSE;
  char *word = g_strndup (input, sp - input);
  NutLink *k = find (word);
  g_free (word);
  if (!k)
    return FALSE;
  char *words = g_strstrip (g_strdup (sp + 1));
  g_ptr_array_add (out, make_result (k, words, 1000));
  g_free (words);
  return TRUE;
}

/* Links whose keyword or name match, among the normal results. */
void
nut_links_search (const char *needle, GPtrArray *out)
{
  load ();
  for (guint i = 0; i < links->len; i++)
    {
      NutLink *k = links->pdata[i];
      char *fk = nut_fold (k->keyword), *fn = nut_fold (k->name);
      int s = strcmp (fk, needle) == 0 ? 1000 : nut_match (fn, needle, TRUE) * 90 / 100;
      g_free (fk);
      g_free (fn);
      if (s <= 0)
        continue;
      char *key = g_strconcat ("link:", k->keyword, NULL);
      s += nut_history_boost (key);
      g_free (key);
      g_ptr_array_add (out, make_result (k, NULL, s));
    }
}

/* "links [filter]": every quick link, for looking them up. Enter puts
 * "kw " into the box. */
void
nut_links_list (const char *filter, GPtrArray *out)
{
  load ();
  char *needle = nut_fold (filter ? filter : "");
  g_strstrip (needle);
  for (guint i = 0; i < links->len; i++)
    {
      NutLink *k = links->pdata[i];
      if (*needle)
        {
          char *fk = nut_fold (k->keyword), *fn = nut_fold (k->name);
          gboolean hit = g_str_has_prefix (fk, needle) || nut_match (fn, needle, TRUE) > 0;
          g_free (fk);
          g_free (fn);
          if (!hit)
            continue;
        }
      GIcon *ic = g_themed_icon_new_with_default_fallbacks (k->type == NUT_LINK_URL ? "web-browser"
                                                                                     : "utilities-terminal");
      /* TRANSLATORS: a quick link in the list: keyword, then its name */
      char *title = nut_link_takes_words (k) ? g_strdup_printf (_("%s words  %s"), k->keyword, k->name)
                                             : g_strdup_printf ("%s  %s", k->keyword, k->name);
      char *sub = k->type == NUT_LINK_TERMINAL ? g_strdup_printf (_("%s · in a terminal"), k->target)
                                               : g_strdup (k->target);
      char *data = g_strconcat ("ins:", k->keyword, " ", NULL);
      g_ptr_array_add (out, nut_result_new (NUT_KIND_LINK, 0, title, sub, ic, data));
      g_free (data);
      g_free (sub);
      g_free (title);
      g_object_unref (ic);
    }
  if (out->len == 0)
    {
      GIcon *ic = g_themed_icon_new_with_default_fallbacks ("web-browser");
      g_ptr_array_add (out, nut_result_new (NUT_KIND_LINK, 0,
                                            links->len ? _("No matching quick link") : _("No quick links yet"),
                                            _("Add them in Properties → Edit quick links…"), ic, NULL));
      g_object_unref (ic);
    }
  g_free (needle);
}

/* "gh, yt, w, …" for the help */
char *
nut_links_keywords (void)
{
  load ();
  GString *s = g_string_new (NULL);
  for (guint i = 0; i < links->len && i < 6; i++)
    g_string_append_printf (s, "%s%s", i ? ", " : "", ((NutLink *) links->pdata[i])->keyword);
  if (links->len > 6)
    g_string_append (s, ", …");
  return g_string_free (s, FALSE);
}
