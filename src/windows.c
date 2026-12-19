/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Window provider: lists open windows via EWMH (_NET_CLIENT_LIST) and
 * activates them with a _NET_ACTIVE_WINDOW request. Plain Xlib, no libwnck.
 * The list is snapshotted when the popup opens; icons load lazily. */
#include "nut.h"
#include <gdk/gdkx.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <string.h>

/* _NET_WM_DESKTOP of a sticky window. Xlib sign-extends 32-bit properties to
 * long, so compare as guint32. */
#define ALL_DESKTOPS 0xFFFFFFFFu

typedef struct {
  Window xid;
  char *title;
  char *f_title;
  char *f_class;     /* folded WM_CLASS res_class */
  char *f_instance;  /* folded WM_CLASS res_name */
  char *class_name;
  long desktop;      /* -1 = sticky / unknown */
  GIcon *icon;       /* lazily resolved */
  gboolean icon_tried;
} Win;

static GPtrArray *wins;

static void
win_free (gpointer p)
{
  Win *w = p;
  g_free (w->title);
  g_free (w->f_title);
  g_free (w->f_class);
  g_free (w->f_instance);
  g_free (w->class_name);
  g_clear_object (&w->icon);
  g_slice_free (Win, w);
}

static Display *
xdpy (void)
{
  GdkDisplay *d = gdk_display_get_default ();
  return GDK_IS_X11_DISPLAY (d) ? GDK_DISPLAY_XDISPLAY (d) : NULL;
}

static Atom
atom (const char *name)
{
  return gdk_x11_get_xatom_by_name (name);
}

/* Returns property data (free with XFree) or NULL. */
static unsigned char *
get_prop (Display *dpy, Window w, Atom prop, Atom type, int format, unsigned long *n_items,
          long max_len)
{
  Atom actual_type;
  int actual_format;
  unsigned long nitems = 0, after;
  unsigned char *data = NULL;

  gdk_x11_display_error_trap_push (gdk_display_get_default ());
  int r = XGetWindowProperty (dpy, w, prop, 0, max_len, False, type, &actual_type,
                              &actual_format, &nitems, &after, &data);
  if (gdk_x11_display_error_trap_pop (gdk_display_get_default ()) || r != Success)
    {
      if (data)
        XFree (data);
      return NULL;
    }
  if (!data || actual_type != type || actual_format != format || nitems == 0)
    {
      if (data)
        XFree (data);
      return NULL;
    }
  if (n_items)
    *n_items = nitems;
  return data;
}

static gboolean
has_atom (Display *dpy, Window w, const char *prop, const char *value)
{
  unsigned long n = 0;
  Atom *a = (Atom *) get_prop (dpy, w, atom (prop), XA_ATOM, 32, &n, 64);
  if (!a)
    return FALSE;
  Atom v = atom (value);
  gboolean found = FALSE;
  for (unsigned long i = 0; i < n; i++)
    if (a[i] == v)
      found = TRUE;
  XFree (a);
  return found;
}

static gboolean
is_normal_window (Display *dpy, Window w)
{
  unsigned long n = 0;
  Atom *types = (Atom *) get_prop (dpy, w, atom ("_NET_WM_WINDOW_TYPE"), XA_ATOM, 32, &n, 16);
  gboolean ok = TRUE; /* no type = normal */
  if (types)
    {
      ok = FALSE;
      for (unsigned long i = 0; i < n; i++)
        if (types[i] == atom ("_NET_WM_WINDOW_TYPE_NORMAL") ||
            types[i] == atom ("_NET_WM_WINDOW_TYPE_DIALOG"))
          ok = TRUE;
      XFree (types);
    }
  return ok && !has_atom (dpy, w, "_NET_WM_STATE", "_NET_WM_STATE_SKIP_TASKBAR");
}

static char *
window_title (Display *dpy, Window w)
{
  char *t = (char *) get_prop (dpy, w, atom ("_NET_WM_NAME"), atom ("UTF8_STRING"), 8, NULL, 1024);
  if (!t)
    t = (char *) get_prop (dpy, w, XA_WM_NAME, XA_STRING, 8, NULL, 1024);
  if (!t)
    return NULL;
  char *r = g_utf8_make_valid (t, -1);
  XFree (t);
  return r;
}

void
nut_windows_refresh (GtkWidget *self)
{
  g_clear_pointer (&wins, g_ptr_array_unref);
  wins = g_ptr_array_new_with_free_func (win_free);

  Display *dpy = xdpy ();
  if (!dpy)
    return;
  Window root = DefaultRootWindow (dpy);
  Window own = 0;
  if (self && gtk_widget_get_window (self))
    own = GDK_WINDOW_XID (gtk_widget_get_window (self));

  unsigned long n = 0;
  Window *list = (Window *) get_prop (dpy, root, atom ("_NET_CLIENT_LIST_STACKING"), XA_WINDOW, 32, &n, 4096);
  if (!list)
    list = (Window *) get_prop (dpy, root, atom ("_NET_CLIENT_LIST"), XA_WINDOW, 32, &n, 4096);
  if (!list)
    return;

  /* stacking order is bottom-to-top: walk backwards so recent windows come first */
  for (long i = (long) n - 1; i >= 0; i--)
    {
      Window w = list[i];
      if (w == own || !is_normal_window (dpy, w))
        continue;
      char *title = window_title (dpy, w);
      if (!title || !*title)
        {
          g_free (title);
          continue;
        }

      Win *x = g_slice_new0 (Win);
      x->xid = w;
      x->title = title;
      x->f_title = nut_fold (title);
      x->desktop = -1;

      XClassHint ch = { NULL, NULL };
      gdk_x11_display_error_trap_push (gdk_display_get_default ());
      Status ok = XGetClassHint (dpy, w, &ch);
      gdk_x11_display_error_trap_pop_ignored (gdk_display_get_default ());
      if (ok)
        {
          x->class_name = g_strdup (ch.res_class ? ch.res_class : ch.res_name);
          x->f_class = nut_fold (ch.res_class ? ch.res_class : "");
          x->f_instance = nut_fold (ch.res_name ? ch.res_name : "");
          if (ch.res_class)
            XFree (ch.res_class);
          if (ch.res_name)
            XFree (ch.res_name);
        }

      unsigned long nd = 0;
      long *desk = (long *) get_prop (dpy, w, atom ("_NET_WM_DESKTOP"), XA_CARDINAL, 32, &nd, 1);
      if (desk)
        {
          x->desktop = (guint32) desk[0] == ALL_DESKTOPS ? -1 : desk[0];
          XFree (desk);
        }
      g_ptr_array_add (wins, x);
    }
  XFree (list);
}

/* _NET_WM_ICON: [w, h, w*h ARGB pixels]..., pick the size closest to 32px */
static GIcon *
net_wm_icon (Display *dpy, Window w)
{
  unsigned long n = 0;
  long *d = (long *) get_prop (dpy, w, atom ("_NET_WM_ICON"), XA_CARDINAL, 32, &n, 1 << 20);
  if (!d)
    return NULL;

  long *best = NULL;
  long best_diff = G_MAXLONG;
  for (unsigned long i = 0; i + 2 <= n;)
    {
      long iw = d[i], ih = d[i + 1];
      if (iw <= 0 || ih <= 0 || iw > 1024 || ih > 1024 || i + 2 + (unsigned long) (iw * ih) > n)
        break;
      long diff = ABS (iw - 32) + (iw < 32 ? 64 : 0); /* prefer >= 32 */
      if (diff < best_diff)
        {
          best_diff = diff;
          best = d + i;
        }
      i += 2 + iw * ih;
    }

  GIcon *ic = NULL;
  if (best)
    {
      int iw = best[0], ih = best[1];
      GdkPixbuf *pb = gdk_pixbuf_new (GDK_COLORSPACE_RGB, TRUE, 8, iw, ih);
      guchar *px = gdk_pixbuf_get_pixels (pb);
      int stride = gdk_pixbuf_get_rowstride (pb);
      for (int y = 0; y < ih; y++)
        for (int xx = 0; xx < iw; xx++)
          {
            unsigned long argb = (unsigned long) best[2 + y * iw + xx];
            guchar *p = px + y * stride + xx * 4;
            p[0] = (argb >> 16) & 0xff;
            p[1] = (argb >> 8) & 0xff;
            p[2] = argb & 0xff;
            p[3] = (argb >> 24) & 0xff;
          }
      ic = G_ICON (pb);
    }
  XFree (d);
  return ic;
}

static GIcon *
win_icon (Win *w)
{
  if (!w->icon_tried)
    {
      w->icon_tried = TRUE;
      /* prefer the theme icon of the matching .desktop app, for consistency */
      GIcon *ic = nut_apps_icon_for_class (w->f_class, w->f_instance);
      w->icon = ic ? g_object_ref (ic) : NULL;
      if (!w->icon && xdpy ())
        w->icon = net_wm_icon (xdpy (), w->xid);
      if (!w->icon)
        w->icon = g_themed_icon_new ("application-x-executable");
    }
  return w->icon;
}

void
nut_windows_search (const char *needle, GPtrArray *out)
{
  if (!wins)
    return;
  for (guint i = 0; i < wins->len; i++)
    {
      Win *w = wins->pdata[i];
      int s = nut_match (w->f_title, needle, FALSE) * 90 / 100;
      if (w->f_class)
        s = MAX (s, nut_match (w->f_class, needle, TRUE));
      if (w->f_instance)
        s = MAX (s, nut_match (w->f_instance, needle, FALSE));
      if (s <= 0)
        continue;

      char *sub = w->desktop >= 0
        ? g_strdup_printf (_("%s · Workspace %ld"), w->class_name ? w->class_name : "", w->desktop + 1)
        : g_strdup (w->class_name ? w->class_name : "");
      char *xid = g_strdup_printf ("%lu", (unsigned long) w->xid);
      /* small bonus: switching to a running window beats starting a new one */
      g_ptr_array_add (out, nut_result_new (NUT_KIND_WINDOW, s + 10, w->title, sub, win_icon (w), xid));
      g_free (xid);
      g_free (sub);
    }
}

void
nut_windows_activate (const char *xid_str, guint32 timestamp)
{
  Display *dpy = xdpy ();
  if (!dpy || !xid_str)
    return;
  Window w = (Window) g_ascii_strtoull (xid_str, NULL, 10);
  Window root = DefaultRootWindow (dpy);

  gdk_x11_display_error_trap_push (gdk_display_get_default ());

  /* switch workspace first if the window lives elsewhere */
  unsigned long nd = 0;
  long *desk = (long *) get_prop (dpy, w, atom ("_NET_WM_DESKTOP"), XA_CARDINAL, 32, &nd, 1);
  if (desk)
    {
      if ((guint32) desk[0] != ALL_DESKTOPS)
        {
          XEvent e = { 0 };
          e.xclient.type = ClientMessage;
          e.xclient.window = root;
          e.xclient.message_type = atom ("_NET_CURRENT_DESKTOP");
          e.xclient.format = 32;
          e.xclient.data.l[0] = desk[0];
          e.xclient.data.l[1] = timestamp;
          XSendEvent (dpy, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
        }
      XFree (desk);
    }

  XEvent e = { 0 };
  e.xclient.type = ClientMessage;
  e.xclient.window = w;
  e.xclient.message_type = atom ("_NET_ACTIVE_WINDOW");
  e.xclient.format = 32;
  e.xclient.data.l[0] = 2; /* source: pager, so the WM honours it */
  e.xclient.data.l[1] = timestamp;
  e.xclient.data.l[2] = 0;
  XSendEvent (dpy, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
  XFlush (dpy);

  gdk_x11_display_error_trap_pop_ignored (gdk_display_get_default ());
}

void
nut_windows_clear (void)
{
  g_clear_pointer (&wins, g_ptr_array_unref);
}
