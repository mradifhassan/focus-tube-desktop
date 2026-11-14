/**
 * @file ui/views/library.c
 * Library page — shows the user's playlists as clickable rows and a
 * watch-history list. Clicking a playlist opens its detail view; clicking a
 * history item plays the video.
 */

#include <gtk/gtk.h>
#include "ui/views/library.h"
#include "app.h"
#include "router.h"
#include "storage.h"

typedef struct {
    FtApp *app;
    GtkWidget *playlist_list;
    GtkWidget *history_box;
} LibraryViewData;

static void
library_view_data_free(gpointer user_data)
{
    LibraryViewData *d = user_data;
    g_free(d);
}

static void
on_library_back_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    ft_router_go_back(user_data);
}

static void
on_playlist_row_activated(GtkButton *btn, gpointer user_data)
{
    LibraryViewData *d = user_data;
    FtApp *app = d->app;
    const gchar *playlist_id = g_object_get_data(G_OBJECT(btn), "playlist-id");
    if (!playlist_id) return;

    GList *pls = ft_app_get_all_cached_playlists(app);
    FtPlaylist *found = NULL;
    for (GList *l = pls; l; l = l->next) {
        FtPlaylist *p = l->data;
        if (g_strcmp0(p->id, playlist_id) == 0) { found = p; break; }
    }
    g_list_free_full(pls, (GDestroyNotify)ft_playlist_free);

    if (!found) return;

    app->selected_playlist = ft_playlist_new();
    app->selected_playlist->id = g_strdup(found->id);
    app->selected_playlist->title = g_strdup(found->title);
    app->selected_playlist->channel_id = g_strdup(found->channel_id);
    app->selected_playlist->channel_name = g_strdup(found->channel_name);
    app->selected_playlist->thumbnail = g_strdup(found->thumbnail);
    app->selected_playlist->video_count = found->video_count;
    for (GList *vl = found->videos; vl; vl = vl->next) {
        FtVideo *src = vl->data;
        FtVideo *vc = ft_video_new();
        vc->id = g_strdup(src->id);
        vc->title = g_strdup(src->title);
        vc->duration = g_strdup(src->duration);
        vc->thumbnail = g_strdup(src->thumbnail);
        vc->channel_id = g_strdup(src->channel_id);
        vc->channel_name = g_strdup(src->channel_name);
        vc->description = g_strdup(src->description);
        vc->avatar_color = g_strdup(src->avatar_color);
        vc->initials = g_strdup(src->initials);
        app->selected_playlist->videos = g_list_append(app->selected_playlist->videos, vc);
    }

    app->watch_video = NULL;
    app->active_view = FT_VIEW_PLAYLIST_DETAIL;
    ft_app_render(app);
    ft_router_sync_hash(app);
}

static void
on_history_item_activated(GtkButton *btn, gpointer user_data)
{
    LibraryViewData *d = user_data;
    FtApp *app = d->app;
    const gchar *video_id = g_object_get_data(G_OBJECT(btn), "video-id");
    if (!video_id) return;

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

    g_clear_pointer(&app->selected_playlist, g_free);
    app->selected_playlist = NULL;

    app->active_view = FT_VIEW_WATCH;
    ft_app_render(app);
    ft_router_sync_hash(app);
}

GtkWidget *
ft_view_library_new(FtApp *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_widget_set_vexpand(box, TRUE);

    LibraryViewData *d = g_new0(LibraryViewData, 1);
    d->app = app;

    /* Header */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(header, TRUE);
    gtk_widget_set_margin_top(header, 6);
    gtk_widget_set_margin_start(header, 6);
    gtk_widget_set_margin_end(header, 6);

    GtkWidget *back = gtk_button_new_with_label("Back");
    gtk_box_append(GTK_BOX(header), back);

    GtkWidget *title = gtk_label_new("Library");
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_widget_set_hexpand(title, TRUE);
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider,
        "label { font-weight: bold; font-size: 1.2rem; color: #ffffff; }");
    GdkDisplay *display = gdk_display_get_default();
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(provider),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
    gtk_box_append(GTK_BOX(header), title);

    g_signal_connect(back, "clicked", G_CALLBACK(on_library_back_clicked), app);

    /* Content area */
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(content, TRUE);
    gtk_widget_set_vexpand(content, TRUE);

    /* Playlists section */
    GtkWidget *pl_label = gtk_label_new("Playlists");
    gtk_widget_set_halign(pl_label, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(pl_label), 0);
    gtk_widget_set_margin_top(pl_label, 12);
    gtk_widget_set_margin_start(pl_label, 6);

    d->playlist_list = gtk_list_box_new();
    gtk_widget_set_hexpand(d->playlist_list, TRUE);

    GtkWidget *pl_scrolled = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(pl_scrolled, TRUE);
    gtk_widget_set_vexpand(pl_scrolled, TRUE);
    gtk_widget_set_size_request(pl_scrolled, -1, 220);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pl_scrolled), d->playlist_list);

    /* Load playlists from storage */
    FtStorage storage;
    const gchar *db_path = g_build_filename(g_get_user_config_dir(), "focustube",
                                            "focustube.ini", NULL);
    if (ft_storage_open(db_path, &storage)) {
        GList *pls = ft_storage_load_playlists(&storage);
        for (GList *l = pls; l; l = l->next) {
            FtPlaylist *p = l->data;
            GtkWidget *row = gtk_button_new_with_label(p->title ? p->title : "Playlist");
            gtk_widget_set_hexpand(row, TRUE);
            gtk_widget_set_halign(row, GTK_ALIGN_START);
            g_object_set_data_full(G_OBJECT(row), "playlist-id",
                                   g_strdup(p->id), g_free);
            g_signal_connect(row, "clicked", G_CALLBACK(on_playlist_row_activated), d);
            gtk_list_box_append(GTK_LIST_BOX(d->playlist_list), row);
        }
        g_list_free_full(pls, (GDestroyNotify)ft_playlist_free);
        ft_storage_close(&storage);
    }
    g_free((gpointer)db_path);

    /* History section */
    GtkWidget *hist_label = gtk_label_new("Watch History");
    gtk_widget_set_halign(hist_label, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(hist_label), 0);
    gtk_widget_set_margin_top(hist_label, 12);
    gtk_widget_set_margin_start(hist_label, 6);

    d->history_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(d->history_box, TRUE);

    GtkWidget *hist_scrolled = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(hist_scrolled, TRUE);
    gtk_widget_set_vexpand(hist_scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(hist_scrolled), d->history_box);

    /* TODO: load watch history from storage and populate history_box */

    gtk_box_append(GTK_BOX(content), pl_label);
    gtk_box_append(GTK_BOX(content), pl_scrolled);
    gtk_box_append(GTK_BOX(content), hist_label);
    gtk_box_append(GTK_BOX(content), hist_scrolled);

    gtk_box_append(GTK_BOX(box), header);
    gtk_box_append(GTK_BOX(box), content);

    g_object_set_data_full(G_OBJECT(box), "library-data", d,
                           library_view_data_free);

    return box;
}
