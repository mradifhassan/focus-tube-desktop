#ifndef FOCUSTUBE_VIDEO_CARD_H
#define FOCUSTUBE_VIDEO_CARD_H

#include <gtk/gtk.h>
#include <cairo.h>
#include <pango/pangocairo.h>

#include "catalog.h"

/* ------------------------------------------------------------------ Custom Cairo/Pango video card widget.
 *
 * A GtkDrawingArea that renders:
 *   - thumbnail (GdkTexture) with rounded corners via Cairo
 *   - duration badge (bottom-right)
 *   - channel avatar circle with initials
 *   - Pango-formatted title + channel name (wrapped, ellipsized)
 *
 * Emits "video-activated" signal with the video id when clicked.
 */

#define FT_TYPE_VIDEO_CARD ft_video_card_get_type()
G_DECLARE_FINAL_TYPE (FtVideoCard, ft_video_card, FT, VIDEO_CARD, GtkDrawingArea)

GtkWidget *ft_video_card_new(FtVideo *video);

/* Set / update the video data and queue a redraw. */
void ft_video_card_set_video(FtVideoCard *card, FtVideo *video);

/* The video object (borrowed, caller retains ownership). */
FtVideo *ft_video_card_get_video(FtVideoCard *card);

/* Signal: emitted when the user clicks the card. */
#define FT_VIDEO_CARD_SIGNAL_ACTIVATED "video-activated"

#endif /* FOCUSTUBE_VIDEO_CARD_H */
