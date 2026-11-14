#ifndef FOCUSTUBE_SEEKBAR_H
#define FOCUSTUBE_SEEKBAR_H

#include <gtk/gtk.h>
#include <cairo.h>
#include <pango/pangocairo.h>

/* ------------------------------------------------------------------ Custom Cairo/Pango interactive timeline scrubber.
 *
 * Renders:
 *   - buffered range (lighter bar)
 *   - played range (colored bar)
 *   - playhead position
 *   - hover timestamp preview (Pango text)
 *
 * Supports click/drag seeking. Emits "seek-requested" with a time in seconds.
 */

#define FT_TYPE_SEEKBAR ft_seekbar_get_type()
G_DECLARE_FINAL_TYPE (FtSeekbar, ft_seekbar, FT, SEEKBAR, GtkDrawingArea)

GtkWidget *ft_seekbar_new(void);

/* Set total duration and current played position (seconds). */
void ft_seekbar_set_duration(FtSeekbar *bar, gdouble duration);
void ft_seekbar_set_position(FtSeekbar *bar, gdouble position);

/* Set buffered range (seconds, 0.0 .. duration). */
void ft_seekbar_set_buffered(FtSeekbar *bar, gdouble buffered);

/* Current values */
gdouble ft_seekbar_get_duration(FtSeekbar *bar);
gdouble ft_seekbar_get_position(FtSeekbar *bar);

#define FT_SEEKBAR_SIGNAL_SEEK_REQUESTED "seek-requested"

#endif /* FOCUSTUBE_SEEKBAR_H */
