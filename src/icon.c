/* Built-in single-colour magnifier icon, rendered from an embedded SVG. */
#include "nut.h"
#include <string.h>

static const char svg_tmpl[] =
  "<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16' viewBox='0 0 16 16'>"
  "<circle cx='6.5' cy='6.5' r='4.6' fill='none' stroke='%s' stroke-width='1.8'/>"
  "<path d='M9.9 9.9L14.2 14.2' fill='none' stroke='%s' stroke-width='2.2' stroke-linecap='round'/>"
  "</svg>";

GIcon *
nut_icon_new (const GdkRGBA *color)
{
  char hex[8];
  g_snprintf (hex, sizeof hex, "#%02x%02x%02x",
              (int) (CLAMP (color->red, 0, 1) * 255 + .5),
              (int) (CLAMP (color->green, 0, 1) * 255 + .5),
              (int) (CLAMP (color->blue, 0, 1) * 255 + .5));
  char *svg = g_strdup_printf (svg_tmpl, hex, hex);
  GBytes *b = g_bytes_new_take (svg, strlen (svg));
  GIcon *ic = g_bytes_icon_new (b);
  g_bytes_unref (b);
  return ic;
}

GIcon *
nut_icon_new_for_mode (NutIconColor mode, GtkWidget *widget)
{
  GdkRGBA c = { 0, 0, 0, 1 };
  if (mode == NUT_ICON_WHITE)
    c.red = c.green = c.blue = 1;
  else if (mode == NUT_ICON_AUTO && widget)
    {
      GtkStyleContext *sc = gtk_widget_get_style_context (widget);
      gtk_style_context_get_color (sc, gtk_style_context_get_state (sc), &c);
    }
  return nut_icon_new (&c);
}
