#ifndef FOCUSTUBE_VIEW_WATCH_H
#define FOCUSTUBE_VIEW_WATCH_H

#include <gtk/gtk.h>
#include "app.h"

/* Builds the watch page (player + title/channel/description + related/queue). */
GtkWidget *ft_view_watch_new(FtApp *app);

#endif /* FOCUSTUBE_VIEW_WATCH_H */
