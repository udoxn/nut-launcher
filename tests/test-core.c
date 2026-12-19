/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Unit tests for the parts that do not need a display: calculator, timer
 * parsing, text folding / matching and emoji search. Run with `make check`. */
#include "nut.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#include <glib/gstdio.h>

/* ------------------------------------------------------------------ calc */

static char *
calc (const char *expr)
{
  double v;
  char *f = nut_fold (expr); /* the launcher folds input before calc */
  gboolean ok = nut_calc_eval (f, &v);
  g_free (f);
  return ok ? nut_calc_format (v) : NULL;
}

#define assert_calc(expr, want)                                                \
  G_STMT_START {                                                               \
    char *got_ = calc (expr);                                                  \
    g_assert_cmpstr (got_, ==, want);                                          \
    g_free (got_);                                                             \
  } G_STMT_END

static void
test_calc_basic (void)
{
  assert_calc ("1+2", "3");
  assert_calc ("2+3*4", "14");
  assert_calc ("(2+3)*4", "20");
  assert_calc ("10/4", "2.5");
  assert_calc ("10 % 3", "1");
  assert_calc ("7 - 10", "-3");
  assert_calc ("1,000*2", "2000");      /* thousands separator */
  assert_calc ("0.1+0.2", "0.3");       /* formatted to 12 digits */
  assert_calc ("3×4", "12");
  assert_calc ("8÷2", "4");
  assert_calc ("１＋２", "3");           /* full-width, via NFKC */
}

static void
test_calc_power (void)
{
  assert_calc ("2^10", "1024");
  assert_calc ("2**3", "8");
  assert_calc ("2^3^2", "512");         /* right associative */
  assert_calc ("2^-1", "0.5");
  assert_calc ("-2^2", "-4");           /* unary minus binds below ^ */
  assert_calc ("(-2)^2", "4");
  assert_calc ("2*-3", "-6");
}

static void
test_calc_functions (void)
{
  assert_calc ("sqrt(16)", "4");
  assert_calc ("sqrt 16", "4");
  assert_calc ("abs(-5)", "5");
  assert_calc ("floor(2.7)+ceil(2.1)", "5");
  assert_calc ("log(1000)", "3");
  assert_calc ("ln(e)", "1");
  assert_calc ("round(pi*100)", "314");
  assert_calc ("=pi", "3.14159265359"); /* '=' forces a bare value */
}

static void
test_calc_special (void)
{
  assert_calc ("1/0", "∞");
  assert_calc ("-1/0", "-∞");
  assert_calc ("0*-1", "0");            /* no negative zero */
  assert_calc ("2^0.5*2^0.5", "2");
  assert_calc ("1e3+1", "1001");        /* scientific notation */
}

static void
test_calc_rejects (void)
{
  const char *bad[] = {
    "", "42", "pi", "-5", "hello", "firefox", "1+", "(1+2", "1+2)", "*3",
    "2 3", "sqrt", "foo(1)", "1++", "0/0", "sqrt(-1)", "1 + あ", "e", "=",
  };
  for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
      char *got = calc (bad[i]);
      if (got)
        g_error ("calc(\"%s\") should fail, got %s", bad[i], got);
    }
}

/* Pasting a huge "((((..." or "----..." used to overflow the stack. */
static void
test_calc_deep_nesting (void)
{
  const char *chars = "(-+";
  for (const char *c = chars; *c; c++)
    {
      GString *s = g_string_new (NULL);
      for (int i = 0; i < 200000; i++)
        g_string_append_c (s, *c);
      g_string_append (s, "1+1");
      double v;
      g_assert_false (nut_calc_eval (s->str, &v));
      g_string_free (s, TRUE);
    }
  /* reasonable nesting still works */
  assert_calc ("((((((((((1+1))))))))))", "2");
  assert_calc ("- - - 1 + 2", "1");
  assert_calc ("sqrt sqrt sqrt 256 + 0", "2");
}

static void
test_calc_format (void)
{
  char *s;
  s = nut_calc_format (1e15);
  g_assert_cmpstr (s, ==, "1e+15");
  g_free (s);
  s = nut_calc_format (123456789012345.0);
  g_assert_cmpstr (s, ==, "123456789012345");
  g_free (s);
  s = nut_calc_format (1.0 / 3);
  g_assert_cmpstr (s, ==, "0.333333333333");
  g_free (s);
}

/* ----------------------------------------------------------------- timer */

#define SEC ((gint64) G_USEC_PER_SEC)

static void
assert_timer (const char *arg, gint64 want_total, const char *want_label)
{
  gint64 end = 0, total = 0;
  char *label = NULL;
  gint64 before = g_get_real_time ();
  if (!nut_timer_parse (arg, &end, &total, &label))
    g_error ("timer \"%s\" should parse", arg);
  g_assert_cmpint (total, ==, want_total);
  g_assert_cmpint (end - total, >=, before);
  g_assert_cmpint (end - total, <=, g_get_real_time ());
  g_assert_cmpstr (label, ==, want_label);
  g_free (label);
}

static void
test_timer_durations (void)
{
  assert_timer ("5", 5 * 60 * SEC, "");          /* bare number = minutes */
  assert_timer ("5m", 5 * 60 * SEC, "");
  assert_timer ("90s", 90 * SEC, "");
  assert_timer ("1h30m", 90 * 60 * SEC, "");
  assert_timer ("1h 30m 10s", (5400 + 10) * SEC, "");
  assert_timer ("1.5h", 90 * 60 * SEC, "");
  assert_timer ("5 minutes", 5 * 60 * SEC, "");
  assert_timer ("2 hours tea", 2 * 3600 * SEC, "tea");
  assert_timer ("3分 カップ麺", 3 * 60 * SEC, "カップ麺");
  assert_timer ("1時間30分", 90 * 60 * SEC, "");
  assert_timer ("３分", 3 * 60 * SEC, "");     /* full-width digits */
  assert_timer ("  10m   pasta", 10 * 60 * SEC, "pasta");
  assert_timer ("5 mails", 5 * 60 * SEC, "mails"); /* "m" must end the word */
}

static void
test_timer_alarm (void)
{
  gint64 end = 0, total = 0;
  char *label = NULL;
  g_assert_true (nut_timer_parse ("7:30 wake up", &end, &total, &label));
  g_assert_cmpstr (label, ==, "wake up");
  g_assert_cmpint (total, >, 0);
  g_assert_cmpint (total, <=, (gint64) 24 * 3600 * SEC);
  GDateTime *dt = g_date_time_new_from_unix_local (end / SEC);
  g_assert_cmpint (g_date_time_get_hour (dt), ==, 7);
  g_assert_cmpint (g_date_time_get_minute (dt), ==, 30);
  g_date_time_unref (dt);
  g_free (label);
}

static void
test_timer_rejects (void)
{
  const char *bad[] = {
    "", "   ", "tea", "0", "0m", "5x", "5mm", "-5", "24:00", "12:60",
    "999999999h", "1e400", "abc 5m",
  };
  for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
      gint64 end, total;
      char *label = NULL;
      if (nut_timer_parse (bad[i], &end, &total, &label))
        g_error ("timer \"%s\" should be rejected (total %" G_GINT64_FORMAT ")", bad[i], total);
    }
}

static void
test_timer_format (void)
{
  char *s = nut_timer_format_remaining (65 * SEC);
  g_assert_cmpstr (s, ==, "1:05");
  g_free (s);
  s = nut_timer_format_remaining (3725 * SEC);
  g_assert_cmpstr (s, ==, "1:02:05");
  g_free (s);
}

/* ------------------------------------------------------------ fold/match */

static void
assert_fold (const char *in, const char *want)
{
  char *got = nut_fold (in);
  g_assert_cmpstr (got, ==, want);
  g_free (got);
}

static void
test_fold (void)
{
  assert_fold ("FireFox", "firefox");
  assert_fold ("カタカナ", "かたかな");
  assert_fold ("ｶﾀｶﾅ", "かたかな");             /* half-width, NFKC */
  assert_fold ("ＡＢＣ１２３", "abc123");
  assert_fold ("Straße", "strasse");
  assert_fold ("ヴ", "ゔ");
  assert_fold ("", "");
  assert_fold (NULL, "");
  assert_fold ("a\xff" "b", "a\xef\xbf\xbd" "b");  /* invalid UTF-8 repaired */
}

static void
test_match_order (void)
{
  /* exact > prefix > word start > substring > fuzzy > nothing */
  int exact = nut_match ("firefox", "firefox", TRUE);
  int prefix = nut_match ("firefox", "fire", TRUE);
  int word = nut_match ("mozilla firefox", "fire", TRUE);
  int sub = nut_match ("campfire", "fire", TRUE);
  int fuzzy = nut_match ("file roller", "frlr", TRUE);
  g_assert_cmpint (exact, ==, 1000);
  g_assert_cmpint (exact, >, prefix);
  g_assert_cmpint (prefix, >, word);
  g_assert_cmpint (word, >, sub);
  g_assert_cmpint (sub, >, fuzzy);
  g_assert_cmpint (fuzzy, >, 0);
  g_assert_cmpint (nut_match ("firefox", "xyz", TRUE), ==, 0);
  /* shorter haystacks win among prefixes */
  g_assert_cmpint (nut_match ("term", "te", FALSE), >, nut_match ("terminal emulator", "te", FALSE));
}

static void
test_match_edge (void)
{
  g_assert_cmpint (nut_match ("firefox", "frfx", FALSE), ==, 0);  /* fuzzy off */
  g_assert_cmpint (nut_match ("firefox", "", TRUE), ==, 0);
  g_assert_cmpint (nut_match ("", "a", TRUE), ==, 0);
  g_assert_cmpint (nut_match (NULL, "a", TRUE), ==, 0);
  g_assert_cmpint (nut_match ("a", "abc", TRUE), ==, 0);
  /* a single latin letter matches word starts only */
  g_assert_cmpint (nut_match ("gimp", "i", TRUE), ==, 0);
  g_assert_cmpint (nut_match ("the gimp", "g", TRUE), >, 0);
  g_assert_cmpint (nut_match ("|fire|camp fire|", "camp", FALSE), >=, 650); /* '|' separates */
  /* multi-byte fuzzy works per code point */
  g_assert_cmpint (nut_match ("てきすとえでぃた", "てえ", TRUE), >, 0);
}

static void
test_match_kana (void)
{
  char *hay = nut_fold ("テキストエディター");
  char *needle = nut_fold ("てきすと");
  g_assert_cmpint (nut_match (hay, needle, TRUE), >=, 800);
  g_free (hay);
  g_free (needle);
}

/* ----------------------------------------------------------------- emoji */

static char *
emoji_first (const char *query)
{
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  char *f = nut_fold (query);
  nut_emoji_search (f, res, 9);
  g_free (f);
  char *first = res->len ? g_strdup (((NutResult *) res->pdata[0])->data) : NULL;
  g_ptr_array_unref (res);
  return first;
}

static void
test_emoji (void)
{
  if (!g_file_test ("/usr/share/ibus/dicts/emoji-en.dict", G_FILE_TEST_EXISTS))
    {
      g_test_skip ("ibus-data is not installed");
      return;
    }
  struct { const char *q, *want; } cases[] = {
    { "fire", "🔥" }, { "cat", "🐈" }, { "sushi", "🍣" },
    { "thumbs up", "👍" }, { "red heart", "❤️" },
  };
  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
    {
      char *got = emoji_first (cases[i].q);
      if (g_strcmp0 (got, cases[i].want) != 0)
        g_error ("emoji \"%s\": want %s, got %s", cases[i].q, cases[i].want, got);
      g_free (got);
    }

  /* skin tones come after the base emoji */
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  nut_emoji_search ("thumbs up", res, 9);
  g_assert_cmpuint (res->len, >, 1);
  g_assert_cmpstr (((NutResult *) res->pdata[0])->data, ==, "👍");
  for (guint i = 1; i < res->len; i++)
    g_assert_true (g_str_has_prefix (((NutResult *) res->pdata[i])->data, "👍")); /* 👍🏻 … 👍🏿 */
  g_ptr_array_set_size (res, 0);

  /* nothing found: no rows; empty query without history: a hint row */
  nut_emoji_search ("zzqqxxnotanemoji", res, 9);
  g_assert_cmpuint (res->len, ==, 0);
  nut_emoji_search ("", res, 9);
  g_assert_cmpuint (res->len, ==, 1);
  g_assert_null (((NutResult *) res->pdata[0])->data);
  g_ptr_array_set_size (res, 0);

  /* a used emoji is listed for the empty query and ranks higher */
  nut_emoji_used ("🚒");
  nut_emoji_search ("", res, 9);
  g_assert_cmpuint (res->len, ==, 1);
  g_assert_cmpstr (((NutResult *) res->pdata[0])->data, ==, "🚒");
  g_ptr_array_unref (res);

  nut_emoji_shutdown ();
}

static void
test_emoji_japanese (void)
{
  if (!g_file_test ("/usr/share/ibus/dicts/emoji-ja.dict", G_FILE_TEST_EXISTS))
    {
      g_test_skip ("Japanese emoji dictionary is not installed");
      return;
    }
  nut_emoji_shutdown ();
  g_setenv ("LANGUAGE", "ja", TRUE);
  g_setenv ("LC_MESSAGES", "ja_JP.UTF-8", TRUE);
  g_setenv ("LC_ALL", "", TRUE);
  struct { const char *q, *want; } cases[] = {
    { "寿司", "🍣" }, { "火", "🔥" }, { "猫", "🐈" }, { "fire", "🔥" },
  };
  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
    {
      char *got = emoji_first (cases[i].q);
      if (g_strcmp0 (got, cases[i].want) != 0)
        g_error ("emoji \"%s\": want %s, got %s", cases[i].q, cases[i].want, got);
      g_free (got);
    }
  nut_emoji_shutdown ();
}

/* -------------------------------------------------------------- commands */

static int cmd_failures;
static char *cmd_reason, *cmd_err;

static void
on_cmd_failed (const char *cmd, const char *reason, const char *err)
{
  cmd_failures++;
  g_free (cmd_reason);
  g_free (cmd_err);
  cmd_reason = g_strdup (reason);
  cmd_err = g_strdup (err);
}

static void
spin (int ms)
{
  gint64 end = g_get_monotonic_time () + ms * 1000;
  while (g_get_monotonic_time () < end)
    if (!g_main_context_iteration (NULL, FALSE))
      g_usleep (2000);
}

/* Runs a command that must fail; returns how long the report took (ms). */
static int
cmd_fail (const char *cmd, const char *reason)
{
  gint64 t0 = g_get_monotonic_time ();
  cmd_failures = 0;
  nut_cmd_set_failed_cb (on_cmd_failed);
  nut_cmd_run (cmd, NUT_CMD_NOTIFY);
  while (!cmd_failures && g_get_monotonic_time () - t0 < 10 * G_USEC_PER_SEC)
    spin (5);
  g_assert_cmpint (cmd_failures, ==, 1);
  if (reason)
    g_assert_cmpstr (cmd_reason, ==, reason);
  return (g_get_monotonic_time () - t0) / 1000;
}

static void
cmd_silent (const char *cmd)
{
  cmd_failures = 0;
  nut_cmd_set_failed_cb (on_cmd_failed);
  nut_cmd_run (cmd, NUT_CMD_NOTIFY);
  spin (300);
  g_assert_cmpint (cmd_failures, ==, 0);
  g_assert_cmpint (waitpid (-1, NULL, WNOHANG), ==, -1); /* finished and reaped */
}

static char *
wait_file (const char *path)
{
  char *s = NULL;
  for (int i = 0; i < 500 && !s; i++)
    {
      spin (10);
      if (g_file_get_contents (path, &s, NULL, NULL) && !*s)
        g_clear_pointer (&s, g_free);
    }
  g_assert_nonnull (s);
  g_unlink (path);
  return g_strchomp (s);
}

static int
count_fds (void)
{
  int n = 0;
  GDir *d = g_dir_open ("/proc/self/fd", 0, NULL);
  while (g_dir_read_name (d))
    n++;
  g_dir_close (d);
  return n;
}

static void
test_cmd_result (void)
{
  cmd_silent ("true");
  cmd_silent ("echo warning >&2");        /* stderr alone is no failure */
  cmd_silent ("kill -TERM $$");           /* asked to quit */
  cmd_silent ("sh -c 'kill -TERM $$'; exit $?");
  cmd_fail ("echo out; echo oops >&2; exit 3", "Exit code 3");
  g_assert_cmpstr (cmd_err, ==, "oops");
  cmd_fail ("exit 1", "Exit code 1");
  g_assert_cmpstr (cmd_err, ==, "");
  cmd_fail ("nut-no-such-command", "Exit code 127");
  g_assert_nonnull (strstr (cmd_err, "not found"));
  cmd_fail ("echo 'unclosed", NULL);
  cmd_fail ("kill -KILL $$", NULL);
  g_assert_true (g_str_has_prefix (cmd_reason, "Killed by signal 9"));
}

static void
test_cmd_output (void)
{
  cmd_fail ("for i in 1 2 3 4 5 6 7; do echo line$i >&2; done; exit 1", NULL);
  g_assert_cmpstr (cmd_err, ==, "line3\nline4\nline5\nline6\nline7");
  cmd_fail ("printf '\\033[1;31mred\\033[0m \\377 <b>&' >&2; exit 1", NULL);
  g_assert_cmpstr (cmd_err, ==, "red \xef\xbf\xbd <b>&");
  /* large output, cut inside multi-byte characters */
  cmd_fail ("yes あいう | tr -d '\\n' | head -c 5000000 >&2; exit 1", NULL);
  g_assert_true (g_utf8_validate (cmd_err, -1, NULL));
  g_assert_cmpint (g_utf8_strlen (cmd_err, -1), ==, 400);
}

static void
test_cmd_daemon (void)
{
  char *path = g_build_filename (g_get_user_data_dir (), "daemon", NULL);
  g_setenv ("NUT_TEST_OUT", path, TRUE);

  /* a child holding stderr open does not delay the result */
  g_assert_cmpint (cmd_fail ("sleep 3 & echo bad >&2; exit 2", "Exit code 2"), <, 2000);
  g_assert_cmpstr (cmd_err, ==, "bad");
  cmd_silent ("sleep 2 &");

  /* it survives the plugin going away, even while writing to stderr */
  nut_cmd_run ("sleep 0.4; echo noise >&2 && echo alive > \"$NUT_TEST_OUT\"", NUT_CMD_NOTIFY);
  nut_cmd_shutdown ();
  char *s = wait_file (path);
  g_assert_cmpstr (s, ==, "alive");
  g_free (s);
  while (waitpid (-1, NULL, 0) > 0) /* abandoned on purpose above */
    ;

  /* and runs in its own session */
  cmd_silent ("cut -d' ' -f6 /proc/$$/stat > \"$NUT_TEST_OUT\"");
  s = wait_file (path);
  g_assert_cmpint (atoi (s), >, 0);
  g_assert_cmpint (atoi (s), !=, getsid (0));
  g_free (s);
  g_free (path);
}

static void
test_cmd_no_leaks (void)
{
  cmd_silent ("true");
  int before = count_fds ();
  for (int i = 0; i < 50; i++)
    nut_cmd_run (i % 2 ? "true" : "echo x >&2; exit 1", NUT_CMD_NOTIFY);
  cmd_failures = 0;
  spin (1500);
  g_assert_cmpint (cmd_failures, ==, 25);
  g_assert_cmpint (count_fds (), ==, before);
  g_assert_cmpint (waitpid (-1, NULL, WNOHANG), ==, -1); /* no zombies */
}

/* The real notification, received by a fake daemon on a private bus. */
static char *note_summary, *note_body;

static void
on_notify_call (GDBusConnection *c, const char *sender, const char *path, const char *iface,
                const char *method, GVariant *params, GDBusMethodInvocation *inv, gpointer u)
{
  g_free (note_summary);
  g_free (note_body);
  g_variant_get_child (params, 3, "s", &note_summary);
  g_variant_get_child (params, 4, "s", &note_body);
  g_dbus_method_invocation_return_value (inv, g_variant_new ("(u)", 1));
}

static void
test_cmd_notification (void)
{
  char *daemon = g_find_program_in_path ("dbus-daemon");
  if (!daemon)
    {
      g_test_skip ("dbus-daemon is not installed");
      return;
    }
  g_free (daemon);
  GTestDBus *tb = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_test_dbus_up (tb);
  /* a connection of its own: the code under test must not rely on ours */
  GDBusConnection *c = g_dbus_connection_new_for_address_sync (
    g_test_dbus_get_bus_address (tb),
    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, NULL);
  g_assert_nonnull (c);
  GDBusNodeInfo *info = g_dbus_node_info_new_for_xml (
    "<node><interface name='org.freedesktop.Notifications'><method name='Notify'>"
    "<arg type='s' direction='in'/><arg type='u' direction='in'/><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='as' direction='in'/>"
    "<arg type='a{sv}' direction='in'/><arg type='i' direction='in'/><arg type='u' direction='out'/>"
    "</method></interface></node>", NULL);
  static const GDBusInterfaceVTable vt = { .method_call = on_notify_call };
  guint reg = g_dbus_connection_register_object (c, "/org/freedesktop/Notifications", info->interfaces[0],
                                                 &vt, NULL, NULL, NULL);
  GVariant *v = g_dbus_connection_call_sync (c, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                             "org.freedesktop.DBus", "RequestName",
                                             g_variant_new ("(su)", "org.freedesktop.Notifications", 0),
                                             NULL, 0, -1, NULL, NULL);
  g_assert_nonnull (v);
  g_variant_unref (v);

  const char *cmd = "echo '<b> & co' >&2; exit 4";
  nut_cmd_set_failed_cb (NULL);
  nut_cmd_run (cmd, NUT_CMD_NOTIFY);
  for (int i = 0; i < 500 && !note_body; i++)
    spin (10);
  g_assert_nonnull (note_summary);
  g_assert_nonnull (strstr (note_summary, cmd));
  g_assert_cmpstr (note_body, ==, "Exit code 4\n&lt;b&gt; &amp; co");
  spin (50); /* let the reply arrive */

  g_free (note_summary);
  g_free (note_body);
  g_dbus_connection_unregister_object (c, reg);
  g_dbus_node_info_unref (info);
  g_dbus_connection_close_sync (c, NULL, NULL);
  g_object_unref (c);
  g_test_dbus_down (tb);
  g_object_unref (tb);
}

/* A fake exo-open runs the wrapper; $SHELL must be reached every time. */
static void
test_cmd_terminal (void)
{
  const char *dir = g_get_user_data_dir ();
  char *exo = g_build_filename (dir, "exo-open", NULL);
  char *shell = g_build_filename (dir, "shell", NULL);
  char *out = g_build_filename (dir, "term", NULL);
  char *old_path = g_strdup (g_getenv ("PATH")), *old_shell = g_strdup (g_getenv ("SHELL"));
  char *path = g_strconcat (dir, ":", old_path, NULL);
  g_assert_true (g_file_set_contents (exo, "#!/bin/sh\nshift 2\nexec \"$@\" 2>/dev/null\n", -1, NULL));
  g_assert_true (g_file_set_contents (shell, "#!/bin/sh\necho open > \"$NUT_TEST_OUT\"\n", -1, NULL));
  g_chmod (exo, 0755);
  g_chmod (shell, 0755);
  g_setenv ("PATH", path, TRUE);
  g_setenv ("SHELL", shell, TRUE);
  g_setenv ("NUT_TEST_OUT", out, TRUE);

  const char *cmds[] = {
    "true", "sleep 0 &", "true # comment", "true \\", "echo 'unclosed", "exit 1",
    "kill -INT 0", /* Ctrl+C: the whole foreground group */
  };
  for (guint i = 0; i < G_N_ELEMENTS (cmds); i++)
    {
      g_test_message ("%s", cmds[i]);
      nut_cmd_run (cmds[i], NUT_CMD_TERMINAL);
      char *s = wait_file (out);
      g_assert_true (g_str_equal (s, "open"));
      g_free (s);
    }
  g_setenv ("PATH", old_path, TRUE);
  if (old_shell)
    g_setenv ("SHELL", old_shell, TRUE);
  g_free (old_path); g_free (old_shell); g_free (path);
  g_free (exo); g_free (shell); g_free (out);
}

int
main (int argc, char **argv)
{
  /* never touch the real usage history */
  char *tmp = g_dir_make_tmp ("nut-test-XXXXXX", NULL);
  g_setenv ("XDG_DATA_HOME", tmp, TRUE);
  g_setenv ("XDG_CACHE_HOME", tmp, TRUE);
  g_setenv ("LANGUAGE", "en", TRUE);

  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/calc/basic", test_calc_basic);
  g_test_add_func ("/calc/power", test_calc_power);
  g_test_add_func ("/calc/functions", test_calc_functions);
  g_test_add_func ("/calc/special", test_calc_special);
  g_test_add_func ("/calc/rejects", test_calc_rejects);
  g_test_add_func ("/calc/deep-nesting", test_calc_deep_nesting);
  g_test_add_func ("/calc/format", test_calc_format);
  g_test_add_func ("/timer/durations", test_timer_durations);
  g_test_add_func ("/timer/alarm", test_timer_alarm);
  g_test_add_func ("/timer/rejects", test_timer_rejects);
  g_test_add_func ("/timer/format", test_timer_format);
  g_test_add_func ("/match/fold", test_fold);
  g_test_add_func ("/match/order", test_match_order);
  g_test_add_func ("/match/edge", test_match_edge);
  g_test_add_func ("/match/kana", test_match_kana);
  g_test_add_func ("/emoji/english", test_emoji);
  g_test_add_func ("/emoji/japanese", test_emoji_japanese);
  g_test_add_func ("/cmd/result", test_cmd_result);
  g_test_add_func ("/cmd/output", test_cmd_output);
  g_test_add_func ("/cmd/daemon", test_cmd_daemon);
  g_test_add_func ("/cmd/no-leaks", test_cmd_no_leaks);
  g_test_add_func ("/cmd/notification", test_cmd_notification);
  g_test_add_func ("/cmd/terminal", test_cmd_terminal);
  int rc = g_test_run ();
  g_free (cmd_reason);
  g_free (cmd_err);

  /* remove the scratch history */
  char *cmd = g_strdup_printf ("rm -rf '%s'", tmp);
  if (g_str_has_prefix (tmp, g_get_tmp_dir ()) && system (cmd) != 0)
    rc = 1;
  g_free (cmd);
  g_free (tmp);
  return rc;
}
