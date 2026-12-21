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
#include <signal.h>
#include <sys/prctl.h>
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
  g_setenv ("LANGUAGE", "en", TRUE);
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
static int note_actions;

static void
on_notify_call (GDBusConnection *c, const char *sender, const char *path, const char *iface,
                const char *method, GVariant *params, GDBusMethodInvocation *inv, gpointer u)
{
  g_free (note_summary);
  g_free (note_body);
  g_variant_get_child (params, 3, "s", &note_summary);
  g_variant_get_child (params, 4, "s", &note_body);
  GVariant *actions = g_variant_get_child_value (params, 5);
  note_actions = g_variant_n_children (actions);
  g_variant_unref (actions);
  g_dbus_method_invocation_return_value (inv, g_variant_new ("(u)", 1));
}

typedef struct {
  GPid pid;
  GDBusConnection *c;
  GDBusNodeInfo *info;
  guint reg;
} FakeDaemon;

static void
die_with_parent (gpointer u)
{
  prctl (PR_SET_PDEATHSIG, SIGTERM);
}

static gboolean
daemon_start (FakeDaemon *d)
{
  char *exe = g_find_program_in_path ("dbus-daemon");
  if (!exe)
    {
      g_test_skip ("dbus-daemon is not installed");
      return FALSE;
    }
  /* Not GTestDBus: it forks a helper without exec, which LSan then reports on.
   * No service directories, so nothing real can be activated. */
  char *conf = g_build_filename (g_get_user_data_dir (), "bus.conf", NULL);
  char *xml = g_strdup_printf ("<busconfig><type>session</type><listen>unix:tmpdir=%s</listen>"
                               "<policy context='default'><allow send_destination='*'/><allow own='*'/><allow eavesdrop='true'/></policy>"
                               "</busconfig>", g_get_user_data_dir ());
  g_assert_true (g_file_set_contents (conf, xml, -1, NULL));
  char *conf_arg = g_strconcat ("--config-file=", conf, NULL);
  const char *argv[] = { exe, conf_arg, "--nofork", "--print-address", NULL };
  int fd;
  char addr[512];
  gsize n = 0;
  g_assert_true (g_spawn_async_with_pipes (NULL, (char **) argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD, die_with_parent, NULL,
                                           &d->pid, NULL, &fd, NULL, NULL));
  while (n < sizeof addr - 1 && read (fd, addr + n, 1) == 1 && addr[n] != '\n')
    n++;
  addr[n] = '\0';
  close (fd);
  g_assert_cmpuint (n, >, 0);
  g_setenv ("DBUS_SESSION_BUS_ADDRESS", addr, TRUE);
  g_free (exe); g_free (conf); g_free (xml); g_free (conf_arg);
  /* a connection of its own: the code under test must not rely on ours */
  GError *err = NULL;
  d->c = g_dbus_connection_new_for_address_sync (
    addr,
    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, &err);
  g_assert_no_error (err);
  d->info = g_dbus_node_info_new_for_xml (
    "<node><interface name='org.freedesktop.Notifications'><method name='Notify'>"
    "<arg type='s' direction='in'/><arg type='u' direction='in'/><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='as' direction='in'/>"
    "<arg type='a{sv}' direction='in'/><arg type='i' direction='in'/><arg type='u' direction='out'/>"
    "</method></interface></node>", NULL);
  static const GDBusInterfaceVTable vt = { .method_call = on_notify_call };
  d->reg = g_dbus_connection_register_object (d->c, "/org/freedesktop/Notifications", d->info->interfaces[0],
                                              &vt, NULL, NULL, NULL);
  GVariant *v = g_dbus_connection_call_sync (d->c, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                             "org.freedesktop.DBus", "RequestName",
                                             g_variant_new ("(su)", "org.freedesktop.Notifications", 0),
                                             NULL, 0, -1, NULL, NULL);
  g_assert_nonnull (v);
  g_variant_unref (v);
  return TRUE;
}

static void
daemon_wait (void)
{
  for (int i = 0; i < 500 && !note_body; i++)
    spin (10);
  g_assert_nonnull (note_summary);
  spin (50); /* let the reply arrive */
}

static void
daemon_stop (FakeDaemon *d)
{
  g_clear_pointer (&note_summary, g_free);
  g_clear_pointer (&note_body, g_free);
  g_dbus_connection_unregister_object (d->c, d->reg);
  g_dbus_node_info_unref (d->info);
  g_dbus_connection_close_sync (d->c, NULL, NULL);
  g_object_unref (d->c);
  kill (d->pid, SIGTERM);
  waitpid (d->pid, NULL, 0);
  g_spawn_close_pid (d->pid);
  spin (50); /* let our side notice the closed connection */
  g_setenv ("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent", TRUE);
}

static void
test_cmd_notification (void)
{
  FakeDaemon d;
  if (!daemon_start (&d))
    return;
  const char *cmd = "echo '<b> & co' >&2; exit 4";
  nut_cmd_set_failed_cb (NULL);
  nut_cmd_run (cmd, NUT_CMD_NOTIFY);
  daemon_wait ();
  g_assert_nonnull (strstr (note_summary, cmd));
  g_assert_cmpstr (note_body, ==, "Exit code 4\n&lt;b&gt; &amp; co");
  daemon_stop (&d);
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

/* ------------------------------------------------------------------- url */

static void
test_url (void)
{
  const char *yes[] = {
    "example.com", "example.co.jp/path", "example.com/index.html", "example.com:8080/a",
    "Example.COM", "www.example.xyz", "https://localhost:3000", "HTTP://example.com",
    "file:///tmp", "example.com?q=a.b", "example.com#x",
  };
  const char *no[] = {
    "", "example", ".com", "a.txt", "example.com foo", "user@example.com", "a/b.com",
    "www.", "www.x", "https://", "12:30", "example.com:", "example.com:abc", "1.5",
  };
  for (guint i = 0; i < G_N_ELEMENTS (yes); i++)
    if (!nut_is_url (yes[i]))
      g_error ("\"%s\" should be a URL", yes[i]);
  for (guint i = 0; i < G_N_ELEMENTS (no); i++)
    if (nut_is_url (no[i]))
      g_error ("\"%s\" should not be a URL", no[i]);
}

/* ----------------------------------------------------------------- files */

static void
touch (const char *rel)
{
  char *p = g_build_filename (g_get_home_dir (), rel, NULL), *d = g_path_get_dirname (p);
  g_assert_cmpint (g_mkdir_with_parents (d, 0755), ==, 0);
  g_assert_true (g_file_set_contents (p, "", 0, NULL));
  g_free (d);
  g_free (p);
}

static NutResult *
find_title (GPtrArray *res, const char *title)
{
  for (guint i = 0; i < res->len; i++)
    if (g_strcmp0 (((NutResult *) res->pdata[i])->title, title) == 0)
      return res->pdata[i];
  return NULL;
}

#define BAD_NAME "sjis\x83\x65\x83\x58.txt" /* Shift-JIS name from an old zip */

static void
test_files_index (void)
{
  touch ("Documents/報告書 2026.txt");
  touch ("Documents/deep/レポート.pdf");
  touch ("proj/node_modules/hiddenmod.js");
  touch (".config/hiddenconf.txt");
  touch ("Documents/" BAD_NAME);
  char *link = g_build_filename (g_get_home_dir (), "Documents/loop", NULL);
  g_assert_cmpint (symlink (g_get_home_dir (), link), ==, 0);
  g_free (link);

  nut_files_set_enabled (TRUE);
  nut_files_refresh (TRUE);
  for (int i = 0; i < 500 && !nut_files_ready (); i++)
    spin (10);
  g_assert_true (nut_files_ready ());

  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  nut_files_search ("報告", res, 6);
  g_assert_cmpuint (res->len, ==, 1); /* once: the symlink loop is not followed */
  NutResult *r = res->pdata[0];
  g_assert_cmpstr (r->subtitle, ==, "~/Documents");
  g_assert_true (g_file_test (r->data, G_FILE_TEST_EXISTS));
  g_ptr_array_set_size (res, 0);

  nut_files_search ("れぽ", res, 6); /* kana-insensitive */
  g_assert_cmpuint (res->len, ==, 1);
  g_ptr_array_set_size (res, 0);
  nut_files_search ("hidden", res, 6);
  nut_files_search ("x", res, 6); /* too short */
  g_assert_cmpuint (res->len, ==, 0);

  /* broken name: shown repaired, opened by its real path */
  nut_files_search ("sjis", res, 6);
  g_assert_cmpuint (res->len, ==, 1);
  r = res->pdata[0];
  g_assert_true (g_utf8_validate (r->title, -1, NULL));
  g_assert_true (g_file_test (r->data, G_FILE_TEST_EXISTS));
  g_ptr_array_set_size (res, 0);

  /* only the best `max` are returned */
  for (int i = 0; i < 20; i++)
    {
      char n[64];
      g_snprintf (n, sizeof n, "many/%s%d.txt", i == 13 ? "bulk" : "some-bulk", i);
      touch (n);
    }
  nut_files_refresh (TRUE);
  for (int i = 0; i < 300 && !res->len; i++)
    {
      spin (10);
      nut_files_search ("bulk", res, 6);
    }
  g_assert_cmpuint (res->len, ==, 6);
  g_assert_nonnull (find_title (res, "bulk13.txt"));

  /* turned off while building: nothing is kept, and it can be turned on again */
  nut_files_refresh (TRUE);
  nut_files_set_enabled (FALSE);
  spin (200);
  g_assert_false (nut_files_ready ());
  nut_files_set_enabled (TRUE);
  nut_files_refresh (FALSE);
  for (int i = 0; i < 500 && !nut_files_ready (); i++)
    spin (10);
  g_assert_true (nut_files_ready ());
  nut_files_shutdown ();
  g_assert_false (nut_files_ready ());
  nut_files_set_enabled (TRUE);
  g_ptr_array_unref (res);
}

static void
test_files_path (void)
{
  touch ("pt/alpha.txt");
  touch ("pt/Alphabet/x");
  touch ("pt/.dotfile");
  touch ("pt/" BAD_NAME);
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  nut_files_path_search ("~/pt/al", res, 9);
  g_assert_cmpuint (res->len, ==, 2);
  g_assert_cmpint (find_title (res, "Alphabet")->kind, ==, NUT_KIND_DIR);
  g_assert_cmpstr (((NutResult *) res->pdata[0])->subtitle, ==, "~/pt");
  g_ptr_array_set_size (res, 0);

  nut_files_path_search ("~/pt/", res, 9);
  g_assert_cmpuint (res->len, ==, 3); /* no dot file */
  for (guint i = 0; i < res->len; i++)
    g_assert_true (g_utf8_validate (((NutResult *) res->pdata[i])->title, -1, NULL));
  g_ptr_array_set_size (res, 0);
  nut_files_path_search ("~/pt/.d", res, 9);
  g_assert_cmpuint (res->len, ==, 1);
  g_ptr_array_set_size (res, 0);

  nut_files_path_search ("~/pt/alpha.txt", res, 9); /* exact match, listed once */
  g_assert_cmpstr (((NutResult *) res->pdata[0])->title, ==, "alpha.txt");
  g_assert_cmpuint (res->len, ==, 1);
  g_ptr_array_set_size (res, 0);

  const char *odd[] = { "~", "/", "//", "~/", "/nonexistent/", "/nonexistent/x", "/..", "~x", "/proc/self/fd/" };
  for (guint i = 0; i < G_N_ELEMENTS (odd); i++)
    {
      nut_files_path_search (odd[i], res, 9);
      g_assert_cmpuint (res->len, <=, 9);
      g_ptr_array_set_size (res, 0);
    }
  nut_files_path_search ("/usr", res, 1);
  g_assert_cmpuint (res->len, ==, 1);
  g_ptr_array_unref (res);
}

/* --------------------------------------------------------------- history */

static void
test_history (void)
{
  if (g_test_subprocess ())
    {
      /* a fresh process reads what the parent saved */
      g_assert_cmpint (nut_history_boost ("hist:a b.desktop"), ==, 60);
      g_assert_cmpint (nut_history_boost ("hist:🔥"), ==, 20);
      g_assert_cmpint (nut_history_boost ("hist:none"), ==, 0);
      g_assert_cmpint (nut_history_boost (NULL), ==, 0);
      return;
    }
  for (int i = 0; i < 3; i++)
    nut_history_bump ("hist:a b.desktop");
  nut_history_bump ("hist:🔥");
  nut_history_bump ("hist:z");
  nut_history_bump ("hist:b");
  GPtrArray *top = nut_history_top ("hist:", 3);
  g_assert_cmpuint (top->len, ==, 3);
  g_assert_cmpstr (top->pdata[0], ==, "hist:a b.desktop");
  g_assert_cmpstr (top->pdata[1], ==, "hist:b"); /* ties: fixed order */
  g_assert_cmpstr (top->pdata[2], ==, "hist:z");
  g_ptr_array_unref (top);
  /* lots of use does not outweigh everything else */
  for (int i = 0; i < 30; i++)
    nut_history_bump ("hist:often");
  g_assert_cmpint (nut_history_boost ("hist:often"), ==, 300);
}

static void
test_history_reload (void)
{
  if (g_test_subprocess ())
    {
      nut_history_load ();
      test_history ();
      return;
    }
  g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_INHERIT_STDERR);
  g_test_trap_assert_passed ();
}

static void
test_history_damaged (void)
{
  char *p = g_build_filename (g_get_user_data_dir (), "nut-launcher", "usage.ini", NULL);
  if (g_test_subprocess ())
    {
      g_assert_true (g_file_set_contents (p, "[usage]\nbig=2147483647\nneg=-5\ntext=abc\n", -1, NULL));
      nut_history_load ();
      g_assert_cmpint (nut_history_boost ("big"), ==, 300);
      g_assert_cmpint (nut_history_boost ("neg"), ==, 0);
      g_assert_cmpint (nut_history_boost ("text"), ==, 0);
      g_free (p);
      return;
    }
  g_free (p);
  g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_INHERIT_STDERR);
  g_test_trap_assert_passed ();
}

/* ------------------------------------------------------------------ apps */

static void
write_app (const char *id, const char *body)
{
  char *dir = g_build_filename (g_get_user_data_dir (), "applications", NULL);
  char *p = g_build_filename (dir, id, NULL);
  char *s = g_strconcat ("[Desktop Entry]\nType=Application\n", body, NULL);
  g_mkdir_with_parents (dir, 0755);
  g_assert_true (g_file_set_contents (p, s, -1, NULL));
  g_free (s);
  g_free (p);
  g_free (dir);
}

static GPtrArray *
app_search (const char *q)
{
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  char *f = nut_fold (q);
  nut_apps_search (f, res);
  g_free (f);
  return res;
}

static void
assert_app (const char *q, const char *title)
{
  GPtrArray *res = app_search (q);
  if (title ? !find_title (res, title) : res->len > 0)
    g_error ("app \"%s\": want %s, got %u results", q, title ? title : "nothing", res->len);
  g_ptr_array_unref (res);
}

static void
test_apps (void)
{
  write_app ("org.test.Term.desktop", "Name=Terminal\nName[ja]=端末\nGenericName=Console\nKeywords=shell;prompt;\n"
                                      "Exec=/bin/true\nStartupWMClass=TermClass\nIcon=term-icon\n");
  write_app ("hidden.desktop", "Name=Invisible\nNoDisplay=true\nExec=/bin/true\n");
  write_app ("plain.desktop", "Name=Painter\nExec=/bin/echo %U\n"); /* no icon, no comment */
  nut_apps_invalidate ();

  assert_app ("term", "Terminal");
  assert_app ("ｔｅｒｍ", "Terminal");
  assert_app ("prompt", "Terminal");
  assert_app ("console", "Terminal");
  assert_app ("echo", "Painter"); /* by executable */
  assert_app ("ptr", "Painter");  /* fuzzy */
  assert_app ("invisible", NULL);

  g_assert_nonnull (nut_apps_icon_for_class ("termclass", ""));
  g_assert_nonnull (nut_apps_icon_for_class ("term", ""));
  g_assert_null (nut_apps_icon_for_class ("unknown", ""));
  g_assert_null (nut_apps_icon_for_class (NULL, NULL));

  /* a newly installed application is noticed */
  write_app ("later.desktop", "Name=Newcomer\nExec=/bin/true\n");
  GPtrArray *res = NULL;
  for (int i = 0; i < 100; i++)
    {
      spin (50);
      res = app_search ("newcomer");
      if (res->len)
        break;
      g_clear_pointer (&res, g_ptr_array_unref);
    }
  g_assert_nonnull (res);
  g_ptr_array_unref (res);

  /* after a language change: the new name, and the English one still works */
  nut_i18n_set_language ("ja");
  nut_apps_invalidate ();
  assert_app ("端末", "端末");
  assert_app ("terminal", "端末");
  nut_i18n_set_language ("");
  nut_apps_shutdown ();
}

/* ------------------------------------------------------------------ i18n */

static void
test_i18n_environ (void)
{
  char *before = g_strdup (g_getenv ("LANGUAGE"));
  nut_i18n_set_language ("ja");
  g_assert_cmpstr (g_getenv ("LANGUAGE"), ==, "ja");
  char **env = nut_i18n_child_environ ();
  g_assert_cmpstr (g_environ_getenv (env, "LANGUAGE"), ==, before);
  g_strfreev (env);
  nut_i18n_set_language ("en");
  nut_i18n_set_language ("");
  g_assert_cmpstr (g_getenv ("LANGUAGE"), ==, before);
  g_free (before);

  GPtrArray *l = nut_i18n_languages ();
  g_assert_cmpstr (l->pdata[0], ==, "");
  g_assert_cmpstr (l->pdata[1], ==, "en");
  for (guint i = 2; i < l->len; i++)
    g_assert_cmpstr (nut_i18n_language_name (l->pdata[i]), !=, "");
  g_ptr_array_unref (l);
}

/* -------------------------------------------------------- running timers */

static int timer_changes;

static void
on_timer_changed (gpointer d)
{
  timer_changes++;
}

static gint64
left_of (guint id)
{
  for (GList *l = nut_timer_list (); l; l = l->next)
    if (((NutTimer *) l->data)->id == id)
      return nut_timer_remaining (l->data);
  return -1;
}

/* At most NUT_TIMER_MAX; each can be paused, also across a restart. */
static void
test_timer_pause_limit (void)
{
  nut_timer_init (NULL, NULL);
  guint ids[NUT_TIMER_MAX];
  for (int i = 0; i < NUT_TIMER_MAX; i++)
    ids[i] = nut_timer_start (g_get_real_time () + (i + 1) * 60 * SEC, (i + 1) * 60 * SEC, NULL);
  for (int i = 0; i < NUT_TIMER_MAX; i++)
    g_assert_cmpuint (ids[i], >, 0);
  g_assert_cmpuint (nut_timer_start (g_get_real_time () + SEC, SEC, NULL), ==, 0);
  g_assert_false (nut_timer_activate ("new:5m one too many"));
  g_assert_cmpuint (nut_timer_count (), ==, NUT_TIMER_MAX);

  /* the launcher says why instead of offering to start one */
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  nut_timer_search ("5m", res);
  g_assert_cmpuint (res->len, ==, 1 + NUT_TIMER_MAX);
  g_assert_null (((NutResult *) res->pdata[0])->data);
  g_assert_nonnull (strstr (((NutResult *) res->pdata[0])->title, "5"));
  g_ptr_array_unref (res);

  /* pause the soonest: it stops counting and moves to the end */
  g_assert_true (nut_timer_toggle_pause (ids[0]));
  g_assert_false (nut_timer_toggle_pause (9999));
  gint64 frozen = left_of (ids[0]);
  g_assert_cmpint (frozen, >, 59 * SEC);
  g_assert_cmpint (frozen, <=, 60 * SEC);
  g_assert_cmpuint (((NutTimer *) g_list_last (nut_timer_list ())->data)->id, ==, ids[0]);
  g_usleep (1100 * 1000);
  g_assert_cmpint (left_of (ids[0]), ==, frozen);
  res = g_ptr_array_new_with_free_func (nut_result_free);
  nut_timer_search ("", res);
  g_assert_nonnull (strstr (((NutResult *) res->pdata[NUT_TIMER_MAX])->subtitle, "Paused"));
  g_ptr_array_unref (res);

  /* still paused after a restart, and still in creation order */
  nut_timer_shutdown ();
  nut_timer_init (NULL, NULL);
  guint prev = 0;
  for (int i = 0; i < NUT_TIMER_MAX; i++)
    {
      guint id = 0;
      for (GList *l = nut_timer_list (); l; l = l->next) /* the i-th by id */
        {
          guint x = ((NutTimer *) l->data)->id;
          if (x > prev && (!id || x < id))
            id = x;
        }
      gint64 want = i == 0 ? frozen : (i + 1) * 60 * SEC;
      g_assert_cmpint (left_of (id), <=, want);
      g_assert_cmpint (left_of (id), >, want - 3 * SEC);
      prev = id;
    }
  NutTimer *last = g_list_last (nut_timer_list ())->data;
  g_assert_true (last->paused);
  g_assert_cmpint (nut_timer_remaining (last), ==, frozen);
  g_assert_cmpuint (nut_timer_count (), ==, NUT_TIMER_MAX);

  /* resumed: counts down again from where it stopped */
  g_assert_true (nut_timer_toggle_pause (last->id));
  g_assert_false (last->paused);
  g_assert_cmpint (nut_timer_remaining (last), <=, frozen);
  g_assert_cmpint (nut_timer_remaining (last), >, frozen - SEC);
  g_assert_cmpuint (((NutTimer *) nut_timer_list ()->data)->id, ==, last->id);

  /* deleting one makes room again */
  nut_timer_cancel (last->id);
  g_assert_true (nut_timer_activate ("new:5m fits again"));
  while (nut_timer_list ())
    nut_timer_cancel (((NutTimer *) nut_timer_list ()->data)->id);
  nut_timer_shutdown ();
}

/* A saved file with more timers than allowed keeps the first ones. */
static void
test_timer_restore_limit (void)
{
  char *store = g_build_filename (g_get_user_data_dir (), "nut-launcher", "timers.ini", NULL);
  GString *s = g_string_new (NULL);
  gint64 end = g_get_real_time () + 3600 * SEC;
  for (int i = 0; i < 8; i++)
    g_string_append_printf (s, "[timer%d]\nend=%" G_GINT64_FORMAT "\ntotal=1\nlabel=\n", i, end);
  g_string_append (s, "[p]\nend=1\ntotal=5\npaused_left=-3\n"); /* damaged pause */
  g_assert_true (g_file_set_contents (store, s->str, -1, NULL));
  g_string_free (s, TRUE);
  nut_timer_init (NULL, NULL);
  g_assert_cmpuint (nut_timer_count (), ==, NUT_TIMER_MAX);
  g_assert_null (((NutTimer *) nut_timer_list ()->data)->label); /* "" means none */
  while (nut_timer_list ())
    nut_timer_cancel (((NutTimer *) nut_timer_list ()->data)->id);
  nut_timer_shutdown ();
  g_free (store);
}

static void
test_timer_run (void)
{
  FakeDaemon d;
  if (!daemon_start (&d))
    return;
  char *store = g_build_filename (g_get_user_data_dir (), "nut-launcher", "timers.ini", NULL);

  /* sorted by end time, saved, restored after a restart */
  nut_timer_init (on_timer_changed, NULL);
  g_assert_null (nut_timer_list ());
  g_assert_true (nut_timer_activate ("new:2h later"));
  g_assert_true (nut_timer_activate ("new:10m [odd]=\\n 日本"));
  g_assert_false (nut_timer_activate ("new:junk"));
  g_assert_false (nut_timer_activate (NULL));
  g_assert_cmpint (timer_changes, ==, 2);
  nut_timer_shutdown ();
  g_assert_cmpuint (nut_timer_count (), ==, 0);
  nut_timer_init (on_timer_changed, NULL);
  g_assert_cmpuint (nut_timer_count (), ==, 2);
  NutTimer *first = nut_timer_list ()->data; /* soonest first */
  char *s = nut_timer_format_remaining (nut_timer_remaining (first));
  g_assert_true (g_str_equal (s, "10:00") || g_str_equal (s, "9:59"));
  g_free (s);
  g_assert_cmpstr (first->label, ==, "[odd]=\\n 日本");

  /* cancelling through the result rows; the file goes with the last timer */
  for (int left = 2; left > 0; left--)
    {
      GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
      nut_timer_search ("", res);
      g_assert_cmpuint (res->len, ==, 1 + left);
      g_assert_true (nut_timer_activate (((NutResult *) res->pdata[1])->data));
      g_ptr_array_unref (res);
      g_assert_cmpuint (nut_timer_count (), ==, left - 1);
    }
  g_assert_false (g_file_test (store, G_FILE_TEST_EXISTS));

  /* expiry notifies, without buttons (no snooze) */
  g_assert_true (nut_timer_activate ("new:1s tea"));
  daemon_wait ();
  g_assert_nonnull (strstr (note_summary, "tea"));
  g_assert_cmpint (note_actions, ==, 0);
  g_assert_cmpuint (nut_timer_count (), ==, 0);
  nut_timer_shutdown ();

  /* expired while the panel was away: reported once. Damaged: ignored. */
  g_clear_pointer (&note_summary, g_free);
  g_clear_pointer (&note_body, g_free);
  g_assert_true (g_file_set_contents (store, "[timer1]\nend=1000000\ntotal=60000000\nlabel=old\n"
                                             "[timer2]\nlabel=no times\n[timer3]\nend=x\ntotal=-1\n", -1, NULL));
  nut_timer_init (NULL, NULL);
  daemon_wait ();
  g_assert_nonnull (strstr (note_summary, "old"));
  g_assert_cmpuint (nut_timer_count (), ==, 0);
  g_assert_false (g_file_test (store, G_FILE_TEST_EXISTS));
  g_assert_true (g_file_set_contents (store, "not a key file", -1, NULL));
  nut_timer_shutdown ();
  nut_timer_init (NULL, NULL);
  g_assert_cmpuint (nut_timer_count (), ==, 0);
  nut_timer_shutdown ();
  g_free (store);
  daemon_stop (&d);
}

/* ----------------------------------------------------------- quick links */

static NutLink *
link_by_kw (const char *kw)
{
  GPtrArray *a = nut_links_get ();
  for (guint i = 0; i < a->len; i++)
    if (g_str_equal (((NutLink *) a->pdata[i])->keyword, kw))
      return a->pdata[i];
  return NULL;
}

static char *
links_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "nut-launcher", "quicklinks.ini", NULL);
}

static void
test_links_expand (void)
{
  NutLink *u = nut_link_new ("gh", "GitHub", NUT_LINK_URL, "https://github.com/search?q=%s&x=%s");
  char *s = nut_link_expand (u, "a b&c/日");
  g_assert_cmpstr (s, ==, "https://github.com/search?q=a%20b%26c%2F%E6%97%A5&x=a%20b%26c%2F%E6%97%A5");
  g_free (s);
  NutLink *bare = nut_link_new ("ex", NULL, NUT_LINK_URL, "example.com/dash");
  g_assert_cmpstr (bare->name, ==, "ex"); /* name defaults to the keyword */
  g_assert_false (nut_link_takes_words (bare));
  s = nut_link_expand (bare, "ignored");
  g_assert_cmpstr (s, ==, "https://example.com/dash");
  g_free (s);
  /* words reach a command as one quoted argument, never as shell code */
  NutLink *c = nut_link_new ("man", "Man", NUT_LINK_TERMINAL, "man %s");
  s = nut_link_expand (c, "x; touch pwned 'q' $(id)");
  g_assert_cmpstr (s, ==, "man 'x; touch pwned '\\''q'\\'' $(id)'");
  g_free (s);
  NutLink *bad = nut_link_new ("b", "B", 77, "x");
  g_assert_cmpint (bad->type, ==, NUT_LINK_TERMINAL); /* clamped */
  GPtrArray *a = nut_links_new_array ();
  g_ptr_array_add (a, u);
  g_ptr_array_add (a, bare);
  g_ptr_array_add (a, c);
  g_ptr_array_add (a, bad);
  g_ptr_array_unref (a);
}

static void
test_links_keywords (void)
{
  const char *good[] = { "gh", "w", "日本", "a-b", "x1", "tt", "ee", "cbx" };
  const char *bad[] = { "", "t", "T", "e", "cb", "CB", "timer", "Emoji", "help", "Links", "タイマー", "絵文字", "へるぷ", "リンク",
                        "a b", "a\tb", "[x]", "a=b", "?w", ">x", "/x", "~x", "=x", "abcdefghijklmnopqrstu" };
  for (guint i = 0; i < G_N_ELEMENTS (good); i++)
    if (!nut_link_keyword_ok (good[i], NULL, NULL))
      g_error ("keyword \"%s\" should be accepted", good[i]);
  for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
      const char *why = NULL;
      if (nut_link_keyword_ok (bad[i], NULL, &why))
        g_error ("keyword \"%s\" should be refused", bad[i]);
      g_assert_nonnull (why);
    }
  GPtrArray *others = nut_links_new_array ();
  g_ptr_array_add (others, nut_link_new ("GH", "x", NUT_LINK_URL, "y"));
  g_assert_false (nut_link_keyword_ok ("gh", others, NULL)); /* duplicate, any case */
  g_assert_true (nut_link_keyword_ok ("gl", others, NULL));
  g_ptr_array_unref (others);
}

static void
test_links_store (void)
{
  char *p = links_path ();
  g_unlink (p);
  nut_links_shutdown ();
  /* examples until there is a file */
  g_assert_cmpuint (nut_links_get ()->len, ==, 5);
  g_assert_nonnull (link_by_kw ("gh"));
  g_assert_cmpint (link_by_kw ("man")->type, ==, NUT_LINK_TERMINAL);

  GPtrArray *a = nut_links_new_array ();
  g_ptr_array_add (a, nut_link_new ("dd", "DuckDuckGo", NUT_LINK_URL, "https://duckduckgo.com/?q=%s"));
  g_ptr_array_add (a, nut_link_new ("up", "Update", NUT_LINK_COMMAND, "apt list --upgradable"));
  g_ptr_array_add (a, nut_link_new ("t", "reserved", NUT_LINK_URL, "x"));   /* skipped */
  g_ptr_array_add (a, nut_link_new ("empty", "no target", NUT_LINK_URL, "")); /* skipped */
  g_assert_true (nut_links_save (a));
  g_ptr_array_unref (a);
  g_assert_cmpuint (nut_links_get ()->len, ==, 2);
  g_assert_cmpstr (link_by_kw ("up")->target, ==, "apt list --upgradable");
  g_assert_cmpint (link_by_kw ("up")->type, ==, NUT_LINK_COMMAND);
  g_assert_null (link_by_kw ("gh")); /* the examples are gone once saved */

  /* edited by hand: noticed without a restart; bad entries are ignored */
  g_usleep (20 * 1000);
  g_assert_true (g_file_set_contents (p,
    "[aw]\nname=ArchWiki\ntype=url\ntarget=https://wiki.archlinux.org/?search=%s\n"
    "[notarget]\nname=x\n[cb]\ntarget=x\n[odd]\ntype=weird\ntarget=example.org\n", -1, NULL));
  g_assert_cmpuint (nut_links_get ()->len, ==, 2);
  g_assert_cmpint (link_by_kw ("odd")->type, ==, NUT_LINK_URL);
  g_assert_cmpstr (link_by_kw ("aw")->name, ==, "ArchWiki");
  g_assert_true (g_file_set_contents (p, "garbage [[[", -1, NULL));
  g_assert_cmpuint (nut_links_get ()->len, ==, 0);

  g_unlink (p);
  g_free (p);
  nut_links_shutdown ();
}

static NutResult *
link_row (const char *input)
{
  static GPtrArray *res;
  g_clear_pointer (&res, g_ptr_array_unref);
  res = g_ptr_array_new_with_free_func (nut_result_free);
  if (!nut_links_query (input, res))
    return NULL;
  g_assert_cmpuint (res->len, ==, 1);
  return res->pdata[0];
}

static void
test_links_query (void)
{
  char *p = links_path ();
  g_unlink (p);
  nut_links_shutdown (); /* the examples */
  NutResult *r = link_row ("gh nut launcher");
  g_assert_cmpstr (r->data, ==, "url:gh\nhttps://github.com/search?q=nut%20launcher");
  g_assert_nonnull (strstr (r->title, "nut launcher"));
  r = link_row ("  GH  x ");
  g_assert_cmpstr (r->data, ==, "url:gh\nhttps://github.com/search?q=x");
  r = link_row ("gh "); /* words still missing */
  g_assert_null (r->data);
  r = link_row ("man printf");
  g_assert_cmpstr (r->data, ==, "term:man\nman 'printf'");
  g_assert_null (link_row ("gh"));        /* no space yet: normal search */
  g_assert_null (link_row ("ghx foo"));
  g_assert_null (link_row ("github foo"));
  g_assert_null (link_row (""));

  /* found by keyword or name among the normal results */
  GPtrArray *res = g_ptr_array_new_with_free_func (nut_result_free);
  nut_links_search ("gh", res);
  g_assert_cmpuint (res->len, ==, 1);
  g_assert_cmpstr (((NutResult *) res->pdata[0])->data, ==, "ins:gh ");
  g_ptr_array_set_size (res, 0);
  nut_links_search ("youtu", res);
  g_assert_cmpuint (res->len, ==, 1);
  g_assert_cmpstr (((NutResult *) res->pdata[0])->data, ==, "ins:yt ");
  g_ptr_array_set_size (res, 0);
  nut_links_search ("zzzz", res);
  g_assert_cmpuint (res->len, ==, 0);
  g_ptr_array_unref (res);

  char *kws = nut_links_keywords ();
  g_assert_cmpstr (kws, ==, "gh, yt, w, deb, man");
  g_free (kws);
  link_row ("gh x"); /* frees the last row */
  g_free (p);
}

int
main (int argc, char **argv)
{
  /* Never touch the user's data, session bus or speakers. Subprocesses share
   * the directory of their parent. */
  char *tmp = g_strdup (g_getenv ("NUT_TEST_DIR"));
  gboolean owner = !tmp;
  if (owner)
    {
      tmp = g_dir_make_tmp ("nut-test-XXXXXX", NULL);
      char *bin = g_build_filename (tmp, "bin", NULL), *paplay = g_build_filename (bin, "paplay", NULL);
      char *path = g_strconcat (bin, ":", g_getenv ("PATH"), NULL);
      char *home = g_build_filename (tmp, "home", NULL);
      g_mkdir_with_parents (bin, 0755);
      g_mkdir_with_parents (home, 0755);
      g_file_set_contents (paplay, "#!/bin/sh\n", -1, NULL);
      g_chmod (paplay, 0755);
      g_setenv ("NUT_TEST_DIR", tmp, TRUE);
      g_setenv ("PATH", path, TRUE);
      g_setenv ("HOME", home, TRUE);
      g_setenv ("XDG_DATA_HOME", tmp, TRUE);
      g_setenv ("XDG_CACHE_HOME", tmp, TRUE);
      g_setenv ("XDG_CONFIG_HOME", tmp, TRUE);
      g_setenv ("XDG_DATA_DIRS", home, TRUE);
      g_setenv ("LANGUAGE", "en", TRUE);
      g_setenv ("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent", TRUE);
      g_free (bin); g_free (paplay); g_free (path); g_free (home);
    }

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
  g_test_add_func ("/timer/pause-limit", test_timer_pause_limit);
  g_test_add_func ("/timer/restore-limit", test_timer_restore_limit);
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
  g_test_add_func ("/cmd/terminal", test_cmd_terminal);
  g_test_add_func ("/url", test_url);
  g_test_add_func ("/links/expand", test_links_expand);
  g_test_add_func ("/links/keywords", test_links_keywords);
  g_test_add_func ("/links/store", test_links_store);
  g_test_add_func ("/links/query", test_links_query);
  g_test_add_func ("/files/index", test_files_index);
  g_test_add_func ("/files/path", test_files_path);
  g_test_add_func ("/history/bump", test_history);
  g_test_add_func ("/history/reload", test_history_reload);
  g_test_add_func ("/history/damaged", test_history_damaged);
  g_test_add_func ("/apps", test_apps);
  g_test_add_func ("/i18n/environ", test_i18n_environ);
  g_test_add_func ("/notify/cmd", test_cmd_notification);
  g_test_add_func ("/notify/timer", test_timer_run);
  int rc = g_test_run ();
  g_free (cmd_reason);
  g_free (cmd_err);

  /* remove the scratch history */
  char *cmd = g_strdup_printf ("rm -rf '%s'", tmp);
  if (owner && g_str_has_prefix (tmp, g_get_tmp_dir ()) && system (cmd) != 0)
    rc = 1;
  g_free (cmd);
  g_free (tmp);
  return rc;
}
