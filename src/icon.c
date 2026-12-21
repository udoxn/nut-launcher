/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* Built-in single-colour magnifier icon, drawn with cairo at the exact
 * device pixel size and snapped to the pixel grid so it stays crisp at any
 * panel size (an SVG designed on a 16px grid blurs when scaled to e.g. 26px). */
#include "nut.h"
#include <math.h>

void
nut_icon_color_for_mode (NutIconColor mode, GtkWidget *widget, GdkRGBA *out)
{
  GdkRGBA c = { 0, 0, 0, 1 };
  if (mode == NUT_ICON_WHITE)
    c.red = c.green = c.blue = 1;
  else if (mode == NUT_ICON_AUTO && widget)
    {
      GtkStyleContext *sc = gtk_widget_get_style_context (widget);
      gtk_style_context_get_color (sc, gtk_style_context_get_state (sc), &c);
      c.alpha = 1;
    }
  *out = c;
}

cairo_surface_t *
nut_icon_surface (int size, int scale, const GdkRGBA *color)
{
  size = MAX (size, 8);
  scale = MAX (scale, 1);
  int P = size * scale; /* device pixels */

  cairo_surface_t *s = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, P, P);
  cairo_t *cr = cairo_create (s);
  gdk_cairo_set_source_rgba (cr, color);

  /* integer stroke widths; odd widths are centred on half pixels */
  double w = MAX (2, round (P * 0.115));
  double hw = MAX (w + 1, round (P * 0.15)); /* handle slightly bolder */
  double off = fmod (w, 2) ? 0.5 : 0;

  double r = round (P * 0.30);
  double c = round (w / 2 + r) + off;     /* ring touches top-left edge */

  cairo_set_line_width (cr, w);
  cairo_arc (cr, c, c, r, 0, 2 * G_PI);
  cairo_stroke (cr);

  /* handle at 45 degrees from the ring's outer edge to the corner */
  double start = c + (r + w / 2) * G_SQRT2 / 2 - 0.5;
  double end = P - hw / 2 - 0.5;
  cairo_set_line_width (cr, hw);
  cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
  cairo_move_to (cr, start, start);
  cairo_line_to (cr, end, end);
  cairo_stroke (cr);

  cairo_destroy (cr);
  cairo_surface_set_device_scale (s, scale, scale);
  return s;
}

GdkPixbuf *
nut_icon_pixbuf (int size, const GdkRGBA *color)
{
  cairo_surface_t *s = nut_icon_surface (size, 1, color);
  GdkPixbuf *pb = gdk_pixbuf_get_from_surface (s, 0, 0, size, size);
  cairo_surface_destroy (s);
  return pb;
}

/* Settings gear in the same single-colour style: 8 teeth around a ring. */
GdkPixbuf *
nut_gear_pixbuf (int size, const GdkRGBA *color)
{
  size = MAX (size, 8);
  cairo_surface_t *s = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, size, size);
  cairo_t *cr = cairo_create (s);
  gdk_cairo_set_source_rgba (cr, color);
  cairo_translate (cr, size / 2.0, size / 2.0);

  const int teeth = 8;
  double step = 2 * G_PI / teeth;
  double ro = size * 0.47, ri = size * 0.34, hole = size * 0.15;
  for (int k = 0; k < teeth; k++)
    {
      double a = k * step - G_PI / 2;
      static const struct { double r, f; } pts[] = { { 0, -0.32 }, { 1, -0.17 }, { 1, 0.17 }, { 0, 0.32 } };
      for (guint i = 0; i < G_N_ELEMENTS (pts); i++)
        {
          double r = pts[i].r ? ro : ri, t = a + pts[i].f * step;
          cairo_line_to (cr, r * cos (t), r * sin (t));
        }
    }
  cairo_close_path (cr);
  cairo_new_sub_path (cr);
  cairo_arc (cr, 0, 0, hole, 0, 2 * G_PI);
  cairo_set_fill_rule (cr, CAIRO_FILL_RULE_EVEN_ODD);
  cairo_fill (cr);
  cairo_destroy (cr);

  GdkPixbuf *pb = gdk_pixbuf_get_from_surface (s, 0, 0, size, size);
  cairo_surface_destroy (s);
  return pb;
}

/* Small single-colour glyphs for the timer windows' buttons. */
GdkPixbuf *
nut_glyph_pixbuf (NutGlyph glyph, int size, const GdkRGBA *color)
{
  size = MAX (size, 8);
  cairo_surface_t *s = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, size, size);
  cairo_t *cr = cairo_create (s);
  gdk_cairo_set_source_rgba (cr, color);
  double P = size, w = MAX (1.5, round (P * 0.14));

  switch (glyph)
    {
    case NUT_GLYPH_PAUSE:
      {
        double bw = round (P * 0.22), h = round (P * 0.62), y = round ((P - h) / 2);
        cairo_rectangle (cr, round (P * 0.22), y, bw, h);
        cairo_rectangle (cr, P - round (P * 0.22) - bw, y, bw, h);
        cairo_fill (cr);
        break;
      }
    case NUT_GLYPH_PLAY:
      cairo_move_to (cr, P * 0.28, P * 0.18);
      cairo_line_to (cr, P * 0.80, P * 0.50);
      cairo_line_to (cr, P * 0.28, P * 0.82);
      cairo_close_path (cr);
      cairo_fill (cr);
      break;
    case NUT_GLYPH_CLOSE:
      cairo_set_line_width (cr, w);
      cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
      cairo_move_to (cr, P * 0.25, P * 0.25);
      cairo_line_to (cr, P * 0.75, P * 0.75);
      cairo_move_to (cr, P * 0.75, P * 0.25);
      cairo_line_to (cr, P * 0.25, P * 0.75);
      cairo_stroke (cr);
      break;
    }
  cairo_destroy (cr);
  GdkPixbuf *pb = gdk_pixbuf_get_from_surface (s, 0, 0, size, size);
  cairo_surface_destroy (s);
  return pb;
}
