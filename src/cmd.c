/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Runs "> command" lines and raises a notification when one fails.
 *
 * stderr goes to an unlinked temporary file rather than a pipe: a daemon or
 * application that keeps it open can then neither delay the result nor be
 * killed by SIGPIPE when the panel restarts. */
#include "nut.h"
#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define TAIL_BYTES 4096
#define TAIL_LINES 5
#define TAIL_CHARS 400

typedef struct {
  char *cmd;
  int err_fd;   /* captured stderr, or -1 */
  guint watch;
} Run;

static GList *runs;
static NutCmdFailed failed_cb;

static void
run_free (gpointer p)
{
  Run *r = p;
  if (r->err_fd >= 0)
    close (r->err_fd);
  g_free (r->cmd);
  g_free (r);
}

/* ---------------------------------------------------------- notification */

static void
on_notified (GObject *src, GAsyncResult *res, gpointer data)
{
  GError *err = NULL;
  GVariant *v = g_dbus_connection_call_finish (G_DBUS_CONNECTION (src), res, &err);
  if (v)
    g_variant_unref (v);
  else
    {
      g_warning ("nut-launcher: cannot notify: %s", err->message);
      g_error_free (err);
    }
}

static void
on_bus (GObject *src, GAsyncResult *res, gpointer data)
{
  GVariant *params = data;
  GDBusConnection *bus = g_bus_get_finish (res, NULL);
  if (bus)
    {
      g_dbus_connection_call (bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                              "org.freedesktop.Notifications", "Notify", params, NULL,
                              G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                              on_notified, NULL); /* the pending call keeps the bus open */
      g_object_unref (bus);
    }
  g_variant_unref (params);
}

static void
notify_failure (const char *cmd, const char *reason, const char *err)
{
  char *shown = g_utf8_strlen (cmd, -1) > 60 ? g_utf8_substring (cmd, 0, 60) : NULL;
  char *name = shown ? g_strconcat (shown, "…", NULL) : g_strdup (cmd);
  /* TRANSLATORS: %s is the command line */
  char *summary = g_strdup_printf (_("Command failed: %s"), name);
  char *text = *err ? g_strdup_printf ("%s\n%s", reason, err) : g_strdup (reason);
  char *body = g_markup_escape_text (text, -1); /* the body is markup */

  GVariantBuilder hints;
  g_variant_builder_init (&hints, G_VARIANT_TYPE ("a{sv}"));
  g_variant_builder_add (&hints, "{sv}", "desktop-entry", g_variant_new_string ("nut-launcher"));
  GVariant *params = g_variant_new ("(susssasa{sv}i)", "Nut Launcher", 0, "dialog-error",
                                    summary, body, NULL, &hints, -1);
  g_bus_get (G_BUS_TYPE_SESSION, NULL, on_bus, g_variant_ref_sink (params));
  g_free (body);
  g_free (text);
  g_free (summary);
  g_free (name);
  g_free (shown);
}

static void
report (const char *cmd, const char *reason, const char *err)
{
  (failed_cb ? failed_cb : notify_failure) (cmd, reason, err);
}

void
nut_cmd_set_failed_cb (NutCmdFailed cb)
{
  failed_cb = cb;
}

/* --------------------------------------------------------------- capture */

static int
open_capture (void)
{
  char *dir = g_build_filename (g_get_user_cache_dir (), "nut-launcher", NULL);
  char *path = g_build_filename (dir, "stderr-XXXXXX", NULL);
  g_mkdir_with_parents (dir, 0700);
  int fd = g_mkstemp_full (path, O_RDWR | O_APPEND | O_CLOEXEC, 0600);
  if (fd >= 0)
    g_unlink (path);
  g_free (path);
  g_free (dir);
  return fd;
}

/* The last few lines of the captured output, as printable valid UTF-8. */
static char *
read_tail (int fd)
{
  struct stat st;
  if (fd < 0 || fstat (fd, &st) != 0 || st.st_size == 0)
    return g_strdup ("");
  char buf[TAIL_BYTES];
  off_t from = st.st_size > TAIL_BYTES ? st.st_size - TAIL_BYTES : 0;
  ssize_t n = pread (fd, buf, sizeof buf, from);
  if (n <= 0)
    return g_strdup ("");

  ssize_t start = 0;
  while (from > 0 && start < n && ((guchar) buf[start] & 0xC0) == 0x80)
    start++; /* do not begin inside a character */
  char *valid = g_utf8_make_valid (buf + start, n - start);

  GString *s = g_string_new (NULL);
  for (const char *p = valid; *p; p = g_utf8_next_char (p))
    {
      if (p[0] == '\033' && p[1] == '[') /* colour codes */
        {
          const char *q = p + 2;
          while (*q >= 0x20 && *q < 0x40)
            q++;
          if (*q >= 0x40 && *q < 0x7f)
            {
              p = q;
              continue;
            }
        }
      gunichar c = g_utf8_get_char (p);
      if (c == '\n' || c == '\t' || !g_unichar_iscntrl (c))
        g_string_append_unichar (s, c);
    }
  g_free (valid);
  g_strstrip (s->str);

  const char *tail = s->str + strlen (s->str);
  int lines = 0, chars = 0;
  while (tail > s->str && chars < TAIL_CHARS)
    {
      const char *prev = g_utf8_prev_char (tail);
      if (*prev == '\n' && ++lines == TAIL_LINES)
        break;
      tail = prev;
      chars++;
    }
  char *out = g_strdup (tail);
  g_string_free (s, TRUE);
  return out;
}

/* ------------------------------------------------------------------- run */

static void
on_child_exit (GPid pid, gint status, gpointer data)
{
  Run *r = data;
  runs = g_list_remove (runs, r);
  g_spawn_close_pid (pid);

  int code = WIFEXITED (status) ? WEXITSTATUS (status) : 0;
  int sig = WIFSIGNALED (status) ? WTERMSIG (status) : code > 128 && code < 128 + NSIG ? code - 128 : 0;
  /* being asked to quit (pkill, logout) is not a failure */
  if ((code || sig) && sig != SIGTERM && sig != SIGINT && sig != SIGHUP)
    {
      char *err = read_tail (r->err_fd);
      char *reason = sig ? g_strdup_printf (_("Killed by signal %d (%s)"), sig, g_strsignal (sig))
                         : g_strdup_printf (_("Exit code %d"), code);
      report (r->cmd, reason, err);
      g_free (reason);
      g_free (err);
    }
  run_free (r);
}

/* own session, so the command outlives the panel */
static void
child_setup (gpointer u)
{
  setsid ();
}

static gboolean
spawn (const char *const *argv, GSpawnFlags flags, GPid *pid, int err_fd, GError **err)
{
  char **env = nut_i18n_child_environ (); /* user's language, not ours */
  gboolean ok = g_spawn_async_with_fds (g_get_home_dir (), (char **) argv, env, flags, child_setup, NULL,
                                        pid, -1, -1, err_fd, err);
  g_strfreev (env);
  return ok;
}

void
nut_cmd_run (const char *cmd, NutCmdMode mode)
{
  GError *err = NULL;
  if (mode == NUT_CMD_TERMINAL)
    {
      /* The command is an argument of its own, so a trailing "&" or "#" and
       * syntax errors cannot break the wrapper. The trap keeps the terminal
       * open when the command is interrupted with Ctrl+C. */
      static const char script[] = "trap : INT; sh -c \"$1\"; trap - INT; exec \"${SHELL:-/bin/sh}\"";
      const char *argv[] = { "exo-open", "--launch", "TerminalEmulator", "sh", "-c", script, "sh", cmd, NULL };
      const char *argv2[] = { "x-terminal-emulator", "-e", "sh", "-c", script, "sh", cmd, NULL };
      if (!spawn (argv, G_SPAWN_SEARCH_PATH, NULL, -1, NULL))
        spawn (argv2, G_SPAWN_SEARCH_PATH, NULL, -1, &err);
    }
  else
    {
      const char *argv[] = { "/bin/sh", "-c", cmd, NULL };
      if (mode == NUT_CMD_QUIET)
        spawn (argv, G_SPAWN_DEFAULT, NULL, -1, &err);
      else
        {
          GPid pid;
          int fd = open_capture (); /* -1: inherit ours, only the exit code is reported */
          if (spawn (argv, G_SPAWN_DO_NOT_REAP_CHILD, &pid, fd, &err))
            {
              Run *r = g_new0 (Run, 1);
              r->cmd = g_strdup (cmd);
              r->err_fd = fd;
              r->watch = g_child_watch_add (pid, on_child_exit, r);
              runs = g_list_prepend (runs, r);
            }
          else if (fd >= 0)
            close (fd);
        }
    }
  if (err)
    {
      g_warning ("nut-launcher: %s", err->message);
      report (cmd, err->message, "");
      g_error_free (err);
    }
}

/* Commands keep running; their result is just no longer reported. */
void
nut_cmd_shutdown (void)
{
  for (GList *i = runs; i; i = i->next)
    g_source_remove (((Run *) i->data)->watch);
  g_list_free_full (runs, run_free);
  runs = NULL;
}
