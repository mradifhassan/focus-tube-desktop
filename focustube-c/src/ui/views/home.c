/**
 * @file ui/views/home.c
 * Home view — category filter chips + paged video grid using video_card widgets.
 */

#include <gtk/gtk.h>
#include "ui/views/home.h"
#include "app.h"
#include "router.h"
#include "ui/widgets/video_card.h"

static void
on_card_activated(FtVideoCard *card, const gchar *video_id, gpointer user_data)
{
    FtApp *app = user_data;

    /* Find the video object in cache */
    GList *all = ft_app_get_all_cached_videos(app);
    FtVideo *found = NULL;
    for (GList *l = all; l; l = l->next) {
        FtVideo *v = l->data;
        if (g_strcmp0(v->id, video_id) == 0) { found = v; break; }
    }
    g_list_free_full(all, (GDestroyNotify)ft_video_free);

    if (found) {
        app->watch_video = ft_video_new();
        app->watch_video->id = g_strdup(found->id);
        app->watch_video->title = g_strdup(found->title);
        app->watch_video->duration = g_strdup(found->duration);
        app->watch_video->thumbnail = g_strdup(found->thumbnail);
        app->watch_video->channel_id = g_strdup(found->channel_id);
        app->watch_video->channel_name = g_strdup(found->channel_name);
        app->watch_video->description = g_strdup(found->description);
        app->watch_video->avatar_color = g_strdup(found->avatar_color);
        app->watch_video->initials = g_strdup(found->initials);
    } else {
        app->watch_video = ft_video_new();
        app->watch_video->id = g_strdup(video_id);
        app->watch_video->title = g_strdup("Video");
        app->watch_video->channel_name = g_strdup("YouTube Channel");
    }

    app->active_view = FT_VIEW_WATCH;
    g_clear_pointer(&app->selected_playlist, g_free);
    app->selected_playlist = NULL;

    ft_app_render(app);
    ft_router_sync_hash(app);
}

GtkWidget *
ft_view_home_new(FtApp *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_widget_set_vexpand(box, TRUE);

    /* Filter chips */
    GtkWidget *chips = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(chips, FALSE);
    gtk_widget_set_halign(chips, GTK_ALIGN_START);
    const gchar *filters[] = { "All", "Playlists", "Science & Physics", "Technology & Math" };
    for (guint i = 0; i < G_N_ELEMENTS(filters); i++) {
        GtkWidget *btn = gtk_button_new_with_label(filters[i]);
        gtk_box_append(GTK_BOX(chips), btn);
    }

    /* Scrolled grid */
    GtkWidget *grid = gtk_flow_box_new();
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(grid), 4);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(grid), 2);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(grid), 16);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(grid), 12);
    gtk_widget_set_hexpand(grid, TRUE);
    gtk_widget_set_vexpand(grid, TRUE);

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_widget_set_hexpand(scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), grid);

    gtk_box_append(GTK_BOX(box), chips);
    gtk_box_append(GTK_BOX(box), scrolled);

    /* Populate grid from catalog */
    GList *videos = ft_app_get_all_cached_videos(app);
    for (GList *l = videos; l; l = l->next) {
        FtVideo *v = l->data;
        GtkWidget *card = ft_video_card_new(v);
        g_signal_connect(card, "video-activated", G_CALLBACK(on_card_activated), app);
        gtk_flow_box_append(GTK_FLOW_BOX(grid), card);
    }
    g_list_free_full(videos, (GDestroyNotify)ft_video_free);

    return box;
}
