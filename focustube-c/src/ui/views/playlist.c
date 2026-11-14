/**
 * @file ui/views/playlist.c
 * Playlist detail page — shows the playlist header and a vertical queue of
 * videos. Clicking a video plays it in the watch page (keeping playlist context
 * for autoplay).
 */

#include <gtk/gtk.h>
#include "ui/views/playlist.h"
#include "app.h"
#include "router.h"
#include "ui/widgets/video_card.h"

typedef struct {
    FtApp *app;
    FtPlaylist *playlist;   /* borrowed */
    GtkWidget *list_box;
} PlaylistViewData;

static void
playlist_view_data_free(gpointer user_data)
{
    PlaylistViewData *d = user_data;
    g_free(d);
}

static void
on_playlist_card_activated(FtVideoCard *card, const gchar *video_id,
                           gpointer user_data)
{
    PlaylistViewData *d = user_data;
    FtApp *app = d->app;

    /* Find the video in the playlist's owned video list */
    FtVideo *found = NULL;
    for (GList *l = d->playlist->videos; l; l = l->next) {
        FtVideo *v = l->data;
        if (g_strcmp0(v->id, video_id) == 0) { found = v; break; }
    }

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

    /* Keep playlist context for autoplay */
    app->selected_playlist = d->playlist;

    app->active_view = FT_VIEW_WATCH;
    ft_app_render(app);
    ft_router_sync_hash(app);
}

static void
on_playlist_back_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    ft_router_go_back(user_data);
}

GtkWidget *
ft_view_playlist_new(FtApp *app, FtPlaylist *playlist)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_widget_set_vexpand(box, TRUE);

    PlaylistViewData *d = g_new0(PlaylistViewData, 1);
    d->app = app;
    d->playlist = playlist;

    /* Header: back + playlist title */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(header, TRUE);
    gtk_widget_set_margin_top(header, 6);
    gtk_widget_set_margin_start(header, 6);
    gtk_widget_set_margin_end(header, 6);

    GtkWidget *back = gtk_button_new_with_label("Back");
    gtk_box_append(GTK_BOX(header), back);

    GtkWidget *title = gtk_label_new(playlist->title ? playlist->title : "Playlist");
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(title, TRUE);
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider,
        "label { font-weight: bold; font-size: 1.2rem; color: #ffffff; }");
    GdkDisplay *display = gdk_display_get_default();
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(provider),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
    gtk_box_append(GTK_BOX(header), title);

    GtkWidget *count = gtk_label_new(playlist->video_count
                                         ? g_strdup_printf("%u videos", playlist->video_count)
                                         : "");
    gtk_widget_set_halign(count, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(count), 0);
    gtk_widget_set_opacity(count, 0.7);
    gtk_box_append(GTK_BOX(header), count);

    g_signal_connect(back, "clicked", G_CALLBACK(on_playlist_back_clicked), app);

    /* Video list (vertical) */
    d->list_box = gtk_list_box_new();
    gtk_widget_set_hexpand(d->list_box, TRUE);
    gtk_widget_set_vexpand(d->list_box, TRUE);

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(scrolled, TRUE);
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), d->list_box);

    for (GList *l = playlist->videos; l; l = l->next) {
        FtVideo *v = l->data;
        GtkWidget *card = ft_video_card_new(v);
        /* Make card full-width in the list */
        gtk_widget_set_hexpand(card, TRUE);
        g_signal_connect(card, "video-activated",
                         G_CALLBACK(on_playlist_card_activated), d);
        gtk_list_box_append(GTK_LIST_BOX(d->list_box), card);
    }

    gtk_box_append(GTK_BOX(box), header);
    gtk_box_append(GTK_BOX(box), scrolled);

    g_object_set_data_full(G_OBJECT(box), "playlist-data", d,
                           playlist_view_data_free);

    return box;
}
