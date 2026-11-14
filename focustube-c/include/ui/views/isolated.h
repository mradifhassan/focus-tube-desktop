#ifndef FOCUSTUBE_VIEW_ISOLATED_H
#define FOCUSTUBE_VIEW_ISOLATED_H

#include <gtk/gtk.h>
#include "app.h"

/* Builds the isolated single-video page (player only, no recommendations). */
GtkWidget *ft_view_isolated_new(FtApp *app, const gchar *video_id);

#endif /* FOCUSTUBE_VIEW_ISOLATED_H */
