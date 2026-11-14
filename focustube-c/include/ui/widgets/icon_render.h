#ifndef FOCUSTUBE_ICON_RENDER_H
#define FOCUSTUBE_ICON_RENDER_H

#include <gtk/gtk.h>
#include <cairo.h>

/* ------------------------------------------------------------------ Vector icon drawing via Cairo (replaces icons.js SVG markup).
 *
 * Draws monochrome SVG-path style icons onto a cairo_t at a given size.
 * Returns a GdkTexture suitable for GtkImage / GtkButton.
 */

typedef enum {
    FT_ICON_PLAY,
    FT_ICON_PAUSE,
    FT_ICON_STOP,
    FT_ICON_CLOSE,
    FT_ICON_SEARCH,
    FT_ICON_BACK,
    FT_ICON_REPEAT,
    FT_ICON_SHUFFLE,
    FT_ICON_FAVORITE,
    FT_ICON_SHARE,
    FT_ICON_DOWNLOAD,
    FT_ICON_SETTINGS,
    FT_ICON_MENU,
    FT_ICON_VIDEO,
    FT_ICON_CHANNEL,
} FtIconName;

/* Render an icon into a GdkTexture of `size` x `size` pixels. */
GdkTexture *ft_icon_render_texture(FtIconName name, gint size, const gchar *hex_color);

/* Draw an icon directly onto a cairo context at (x, y) with the given size. */
void ft_icon_render_cairo(cairo_t *cr, FtIconName name, gdouble x, gdouble y,
                          gdouble size, const gdouble *rgba);

#endif /* FOCUSTUBE_ICON_RENDER_H */
