/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Clipboard history. Kept in memory only (never written to disk); entries
 * offered by password managers are skipped. */
#include "nut.h"
#include <string.h>

#define MAX_ITEMS     200
#define MAX_TEXT_LEN  (512 * 1024)
#define FOLD_LEN      4096

typedef struct {
  char *text;
  char *fold;   /* folded prefix used for search */
  gint64 time;  /* wall clock, usec */
} Clip;

static GQueue items = G_QUEUE_INIT; /* newest first */
static gboolean enabled = TRUE;
static GtkClipboard *clipboard;
static gulong handler;
static guint serial; /* drops stale async replies */

/* SHA-256 of recent secrets: clipboard managers (e.g. clipman) re-offer a
 * copied password without the hint once the password manager lets go, so we
 * remember a hash (never the text) and skip it when it comes back. */
#define MAX_SECRETS 32
static GQueue secrets = G_QUEUE_INIT;

static char *
digest (const char *text)
{
  return g_compute_checksum_for_string (G_CHECKSUM_SHA256, text, -1);
}

static gboolean
is_secret (const char *text)
{
  if (!secrets.length)
    return FALSE;
  char *d = digest (text);
  gboolean found = g_queue_find_custom (&secrets, d, (GCompareFunc) g_strcmp0) != NULL;
  g_free (d);
  return found;
}

static void
on_secret_text (GtkClipboard *cb, const char *text, gpointer data)
{
  if (!text)
    return;
  g_queue_push_head (&secrets, digest (text));
  while (secrets.length > MAX_SECRETS)
    g_free (g_queue_pop_tail (&secrets));
}

static void
clip_free (gpointer p)
{
  Clip *c = p;
  g_free (c->text);
  g_free (c->fold);
  g_slice_free (Clip, c);
}

static void
add_text (const char *text)
{
  if (!text || !*text || strlen (text) > MAX_TEXT_LEN || !g_utf8_validate (text, -1, NULL))
    return;
  /* ignore whitespace-only */
  const char *p = text;
  while (*p && g_ascii_isspace (*p))
    p++;
  if (!*p || is_secret (text))
    return;

  for (GList *l = items.head; l; l = l->next)
    {
      Clip *c = l->data;
      if (strcmp (c->text, text) == 0)
        {
          /* move to front */
          g_queue_unlink (&items, l);
          c->time = g_get_real_time ();
          g_queue_push_head_link (&items, l);
          return;
        }
    }

  Clip *c = g_slice_new0 (Clip);
  c->text = g_strdup (text);
  const char *end = text;
  for (int i = 0; *end && i < FOLD_LEN; i++)
    end = g_utf8_next_char (end);
  char *head = g_strndup (text, end - text);
  c->fold = nut_fold (head);
  g_free (head);
  c->time = g_get_real_time ();
  g_queue_push_head (&items, c);

  while (items.length > MAX_ITEMS)
    clip_free (g_queue_pop_tail (&items));
}

static void
on_text (GtkClipboard *cb, const char *text, gpointer data)
{
  if (GPOINTER_TO_UINT (data) != serial || !enabled)
    return;
  add_text (text);
}

static void
on_targets (GtkClipboard *cb, GdkAtom *atoms, gint n, gpointer data)
{
  if (GPOINTER_TO_UINT (data) != serial || !enabled || !atoms)
    return;
  gboolean has_text = FALSE;
  for (int i = 0; i < n; i++)
    {
      char *name = gdk_atom_name (atoms[i]);
      /* KeePassXC, KDE and others mark secrets with this target */
      gboolean secret = g_strcmp0 (name, "x-kde-passwordManagerHint") == 0;
      g_free (name);
      if (secret)
        {
          gtk_clipboard_request_text (cb, on_secret_text, NULL);
          return;
        }
    }
  has_text = gtk_targets_include_text (atoms, n);
  if (has_text)
    gtk_clipboard_request_text (cb, on_text, data);
}

static void
on_owner_change (GtkClipboard *cb, GdkEvent *ev, gpointer u)
{
  if (!enabled)
    return;
  serial++;
  gtk_clipboard_request_targets (cb, on_targets, GUINT_TO_POINTER (serial));
}

void
nut_clip_init (void)
{
  if (clipboard)
    return;
  clipboard = gtk_clipboard_get (GDK_SELECTION_CLIPBOARD);
  handler = g_signal_connect (clipboard, "owner-change", G_CALLBACK (on_owner_change), NULL);
}

void
nut_clip_set_enabled (gboolean e)
{
  enabled = e;
  if (!e)
    g_queue_clear_full (&items, clip_free);
}

gboolean
nut_clip_enabled (void)
{
  return enabled;
}

void
nut_clip_shutdown (void)
{
  if (clipboard && handler)
    g_signal_handler_disconnect (clipboard, handler);
  handler = 0;
  clipboard = NULL;
  serial++;
  g_queue_clear_full (&items, clip_free);
  g_queue_clear_full (&secrets, g_free);
}

static char *
age_text (gint64 t)
{
  gint64 s = (g_get_real_time () - t) / G_USEC_PER_SEC;
  if (s < 60)
    return g_strdup (_("just now"));
  if (s < 3600)
    return g_strdup_printf (g_dngettext (GETTEXT_PACKAGE, "%d minute ago", "%d minutes ago", s / 60),
                            (int) (s / 60));
  if (s < 86400)
    return g_strdup_printf (g_dngettext (GETTEXT_PACKAGE, "%d hour ago", "%d hours ago", s / 3600),
                            (int) (s / 3600));
  return g_strdup_printf (g_dngettext (GETTEXT_PACKAGE, "%d day ago", "%d days ago", s / 86400),
                          (int) (s / 86400));
}

/* one-line preview: whitespace runs collapsed, limited length */
static char *
preview (const char *text)
{
  GString *s = g_string_new (NULL);
  gboolean space = FALSE;
  int chars = 0;
  for (const char *p = text; *p && chars < 200; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      if (g_unichar_isspace (c))
        {
          space = s->len > 0;
          continue;
        }
      if (space)
        {
          g_string_append_c (s, ' ');
          chars++;
          space = FALSE;
        }
      g_string_append_unichar (s, c);
      chars++;
    }
  return g_string_free (s, FALSE);
}

void
nut_clip_search (const char *needle, GPtrArray *out, int max)
{
  GIcon *ic = g_themed_icon_new_with_default_fallbacks ("edit-paste");
  int idx = 0;
  for (GList *l = items.head; l && (int) out->len < max; l = l->next, idx++)
    {
      Clip *c = l->data;
      int s;
      if (*needle)
        {
          const char *hit = strstr (c->fold, needle);
          if (!hit)
            continue;
          s = 1000 - MIN (idx, 500);
        }
      else
        s = 1000 - idx;

      char *title = preview (c->text);
      glong len = g_utf8_strlen (c->text, -1);
      char *age = age_text (c->time);
      /* TRANSLATORS: "<age> · <n> characters · key hints" */
      char *sub = g_strdup_printf (g_dngettext (GETTEXT_PACKAGE,
                                                "%s · %ld character · Enter: copy / Shift+Delete: remove from history",
                                                "%s · %ld characters · Enter: copy / Shift+Delete: remove from history",
                                                len),
                                   age, len);
      g_ptr_array_add (out, nut_result_new (NUT_KIND_CLIP, s, title, sub, ic, c->text));
      g_free (sub);
      g_free (age);
      g_free (title);
    }
  g_object_unref (ic);
}

void
nut_clip_remove (const char *text)
{
  for (GList *l = items.head; l; l = l->next)
    {
      Clip *c = l->data;
      if (strcmp (c->text, text) == 0)
        {
          g_queue_delete_link (&items, l);
          clip_free (c);
          return;
        }
    }
}

guint
nut_clip_count (void)
{
  return items.length;
}
