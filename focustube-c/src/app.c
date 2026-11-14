/**
 * @file app.c
 * Application state & lifecycle.
 * Replaces renderer/src/app.js (FreeTubeApp shell + state).
 *
 * Owns the GtkStack-based view router, data cache, and coordinates
 * between storage, api, catalog, router, and player modules.
 * All UI updates happen on the GLib main thread only.
 */

#include <string.h>

#include "app.h"
#include "config.h"
#include "storage.h"
#include "catalog.h"
#include "router.h"
#include "player.h"
#include "api.h"

#include "ui/views/home.h"
#include "ui/views/watch.h"
#include "ui/views/search.h"
#include "ui/views/channel.h"
#include "ui/views/playlist.h"
#include "ui/views/library.h"
#include "ui/views/isolated.h"

/* ------------------------------------------------------------------ Lifecycle */

void
ft_app_init(FtApp *app)
{
    app->active_view = FT_VIEW_HOME;
    app->selected_channel_id = NULL;
    app->selected_channel_catalog = NULL;
    app->selected_playlist = NULL;
    app->channel_tab = g_strdup("videos");
    app->search_query = g_strdup("");
    app->feed_filter = g_strdup("all");

    app->sidebar_expanded = TRUE;
    app->is_mobile = FALSE;

    app->watch_video = NULL;
    app->watch_history_stack = NULL;
    app->description_expanded = FALSE;

    app->playlist_autoplay = TRUE;
    app->playlist_repeat = FALSE;
    app->playlist_shuffle = FALSE;

    app->data_cache = g_hash_table_new_full(g_str_hash, g_str_equal,
                                            g_free, (GDestroyNotify)ft_catalog_free);
    app->data_revision = 0;
    app->all_videos_cache = NULL;
    app->all_videos_rev = G_MAXUINT;
    app->all_playlists_cache = NULL;
    app->all_playlists_rev = G_MAXUINT;
    app->related_engines = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                 g_free, (GDestroyNotify)ft_related_engine_free);

    app->grid_rendered = 0;
    app->grid_get_list = NULL;

    app->player = ft_player_new();

    app->yt_dlp_pid = 0;
    app->yt_dlp_stdout_fd = -1;
    app->yt_dlp_source = NULL;

    app->isolated_video_id = NULL;
    app->isolated_video_data = NULL;

    app->show_user_modal = FALSE;
    app->user_name = NULL;
    app->privacy_shield = TRUE;

    /* Load persisted channels + catalog cache from GKeyFile */
    FtStorage storage;
    const gchar *db_path = g_build_filename(g_get_user_config_dir(), "focustube",
                                            "focustube.ini", NULL);
    if (ft_storage_open(db_path, &storage)) {
        GList *channel_ids = NULL;
        ft_storage_load_channels(&storage, &channel_ids);
        g_list_free_full(channel_ids, g_free);
        ft_storage_close(&storage);
    }
    g_free((gpointer)db_path);

    /* Load built-in catalog into the data cache so the home/channel views
     * have videos to display. Ownership of each FtCatalog is transferred
     * to app->data_cache (which frees them with ft_catalog_free). */
    GHashTable *builtin = ft_catalog_get_builtin_catalog();
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, builtin);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        g_hash_table_insert(app->data_cache, g_strdup(key), value);
    }
    /* builtin hash-table structure is leaked (one-time); its values are now
     * owned by app->data_cache. */
}

void
ft_app_free(FtApp *app)
{
    g_clear_pointer(&app->selected_channel_id, g_free);
    g_clear_pointer(&app->channel_tab, g_free);
    g_clear_pointer(&app->search_query, g_free);
    g_clear_pointer(&app->feed_filter, g_free);
    g_clear_pointer(&app->isolated_video_id, g_free);

    if (app->watch_video) ft_video_free(app->watch_video);
    g_list_free(app->watch_history_stack); /* borrowed refs only */

    if (app->isolated_video_data) ft_video_free(app->isolated_video_data);

    g_hash_table_destroy(app->data_cache);
    g_hash_table_destroy(app->related_engines);

    g_list_free(app->all_videos_cache);
    g_list_free(app->all_playlists_cache);

    if (app->player) ft_player_free(app->player);
}

void
ft_app_quit(FtApp *app)
{
    if (app->app)
        g_application_quit(G_APPLICATION(app->app));
}

/* ------------------------------------------------------------------ Render */

void
ft_app_render(FtApp *app)
{
    if (!app->window) return;

    app->stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(app->stack),
                                  GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT);
    gtk_stack_set_transition_duration(GTK_STACK(app->stack), 200);

    /* Header bar */
    GtkWidget *header = gtk_header_bar_new();
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header),
                                    gtk_label_new("FocusTube"));
    gtk_window_set_titlebar(GTK_WINDOW(app->window), header);

    /* Root box: headerbar already set as titlebar; add stack directly */
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(app->window), box);
    gtk_box_append(GTK_BOX(box), app->stack);

    /* Build current view into the stack */
    ft_app_render_body(app);

    gtk_window_present(GTK_WINDOW(app->window));
}

void
ft_app_render_body(FtApp *app)
{
    /* Remove all children from stack */
    GListModel *model = G_LIST_MODEL(gtk_stack_get_pages(GTK_STACK(app->stack)));
    guint n = g_list_model_get_n_items(model);
    while (n > 0) {
        GtkStackPage *page = (GtkStackPage *)g_list_model_get_item(model, 0);
        GtkWidget *child = gtk_stack_page_get_child(page);
        gtk_stack_remove(GTK_STACK(app->stack), child);
        g_object_unref(page);
        n--;
    }
    g_object_unref(model);

    GtkWidget *view = NULL;

    switch (app->active_view) {
    case FT_VIEW_HOME:
        view = ft_view_home_new(app);
        break;
    case FT_VIEW_SEARCH:
        view = ft_view_search_new(app);
        break;
    case FT_VIEW_CHANNEL:
        view = ft_view_channel_new(app, NULL);
        break;
    case FT_VIEW_LIBRARY:
        view = ft_view_library_new(app);
        break;
    case FT_VIEW_PLAYLIST_DETAIL:
        view = ft_view_playlist_new(app, app->selected_playlist);
        break;
    case FT_VIEW_WATCH:
        view = ft_view_watch_new(app);
        break;
    case FT_VIEW_ISOLATED:
        view = ft_view_isolated_new(app, app->isolated_video_id);
        break;
    }

    if (view) {
        const gchar *name = "view";
        gtk_stack_add_named(GTK_STACK(app->stack), view, name);
        gtk_stack_set_visible_child_name(GTK_STACK(app->stack), name);
    }

    /* Scroll content to top */
    ft_app_scroll_main_to_top(app, TRUE);
}

void
ft_app_scroll_main_to_top(FtApp *app, gboolean instant)
{
    /* In GTK4 we scroll the scrolled window / viewport if present */
    (void)app; (void)instant;
}

/* ------------------------------------------------------------------ Data helpers */

void
ft_app_bump_revision(FtApp *app)
{
    app->data_revision++;
    app->all_videos_rev = G_MAXUINT;   /* invalidate caches */
    app->all_playlists_rev = G_MAXUINT;
}

GList *
ft_app_get_all_cached_videos(FtApp *app)
{
    if (app->all_videos_cache && app->all_videos_rev == app->data_revision)
        return app->all_videos_cache;

    GList *all = NULL;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, app->data_cache);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        FtCatalog *cat = value;
        for (GList *l = cat->videos; l; l = l->next) {
            FtVideo *v = l->data;
            /* attach channel color/initials from channel list copy */
            FtVideo *copy = g_new0(FtVideo, 1);
            copy->id = g_strdup(v->id);
            copy->title = g_strdup(v->title);
            copy->duration = g_strdup(v->duration);
            copy->thumbnail = g_strdup(v->thumbnail);
            copy->channel_id = g_strdup(v->channel_id);
            copy->channel_name = g_strdup(v->channel_name);
            copy->description = g_strdup(v->description);
            copy->avatar_color = g_strdup(v->avatar_color ? v->avatar_color : "bg-red-600");
            copy->initials = g_strdup(v->initials ? v->initials : "YT");
            all = g_list_append(all, copy);
        }
    }
    g_list_free(app->all_videos_cache);
    app->all_videos_cache = all;
    app->all_videos_rev = app->data_revision;
    return all;
}

GList *
ft_app_get_all_cached_playlists(FtApp *app)
{
    if (app->all_playlists_cache && app->all_playlists_rev == app->data_revision)
        return app->all_playlists_cache;

    GList *all = NULL;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, app->data_cache);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        FtCatalog *cat = value;
        for (GList *l = cat->playlists; l; l = l->next) {
            FtPlaylist *p = l->data;
            FtPlaylist *copy = g_new0(FtPlaylist, 1);
            copy->id = g_strdup(p->id);
            copy->title = g_strdup(p->title);
            copy->thumbnail = g_strdup(p->thumbnail);
            copy->channel_id = g_strdup(p->channel_id);
            copy->channel_name = g_strdup(p->channel_name);
            copy->video_count = p->video_count;
            all = g_list_append(all, copy);
        }
    }
    g_list_free(app->all_playlists_cache);
    app->all_playlists_cache = all;
    app->all_playlists_rev = app->data_revision;
    return all;
}

FtPlaylist *
ft_app_find_playlist_for_video(FtApp *app, const gchar *video_id)
{
    if (!video_id) return NULL;
    GList *pls = ft_app_get_all_cached_playlists(app);
    for (GList *l = pls; l; l = l->next) {
        FtPlaylist *p = l->data;
        for (GList *v = p->videos; v; v = v->next) {
            FtVideo *vid = v->data;
            if (g_strcmp0(vid->id, video_id) == 0) return p;
        }
    }
    return NULL;
}

const gchar *
ft_app_classify_video_subject(FtApp *app, FtVideo *video)
{
    (void)app;
    return ft_classify_subject(video ? video->description : NULL);
}
