#ifndef FOCUSTUBE_VIEW_HOME_H
#define FOCUSTUBE_VIEW_HOME_H

#include <gtk/gtk.h>
#include "app.h"

/* Builds the home view (category filter pills + paged video grid).
 * Returns a GtkWidget* to push onto the GtkStack. */
GtkWidget *ft_view_home_new(FtApp *app);

#endif /* FOCUSTUBE_VIEW_HOME_H */
