/**
 * @file router.c
 * Hash-based deep-link routing wrapped around GtkStack.
 * Replaces renderer/src/router.js.
 *
 * Routes:
 *   #/                                   -> home
 *   #/v/VIDEO_ID                         -> isolated single-video
 *   #/channel/SLUG                       -> channel
 *   #/channel/SLUG/playlist/ID           -> playlist detail
 *   #/channel/SLUG/playlist/ID/video/N   -> playlist video
 *   #/channel/SLUG/video/VIDEO_ID        -> channel video
 *   #/library                            -> library
 *   #/search/QUERY                       -> search
 */

#include <string.h>

#include "router.h"
#include "app.h"
#include "config.h"

/* ------------------------------------------------------------------ Parse */

FtRoute *
ft_router_parse_route(const gchar *hash)
{
    FtRoute *r = g_new0(FtRoute, 1);
    if (!hash) { r->type = FT_ROUTE_HOME; return r; }

    /* #/v/VIDEO_ID */
    if (g_str_has_prefix(hash, "#/v/")) {
        r->type = FT_ROUTE_ISOLATED;
        r->video_id = g_strdup(hash + 4);
        return r;
    }

    /* #/channel/KEY/playlist/ID/video/N */
    {
        const gchar *p = hash;
        if (g_str_has_prefix(p, "#/channel/")) p += 10;
        gchar *key = NULL, *plid = NULL;
        guint idx = 0;
        if (sscanf(p, "%m[^/]/playlist/%m[^/]/video/%u", &key, &plid, &idx) == 3) {
            r->type = FT_ROUTE_PLAYLIST_VIDEO;
            r->channel_key = key;
            r->playlist_id = plid;
            r->playlist_index = idx;
            return r;
        }
        g_free(key); g_free(plid);
    }

    /* #/channel/KEY/playlist/ID */
    {
        const gchar *p = hash;
        if (g_str_has_prefix(p, "#/channel/")) p += 10;
        gchar *key = NULL, *plid = NULL;
        if (sscanf(p, "%m[^/]/playlist/%m[^/]", &key, &plid) == 2) {
            r->type = FT_ROUTE_PLAYLIST;
            r->channel_key = key;
            r->playlist_id = plid;
            return r;
        }
        g_free(key); g_free(plid);
    }

    /* #/channel/KEY/video/ID */
    {
        const gchar *p = hash;
        if (g_str_has_prefix(p, "#/channel/")) p += 10;
        gchar *key = NULL, *vid = NULL;
        if (sscanf(p, "%m[^/]/video/%m[^/]", &key, &vid) == 2) {
            r->type = FT_ROUTE_CHANNEL_VIDEO;
            r->channel_key = key;
            r->video_id = vid;
            return r;
        }
        g_free(key); g_free(vid);
    }

    /* #/channel/KEY */
    {
        const gchar *p = hash;
        if (g_str_has_prefix(p, "#/channel/")) p += 10;
        /* channel key is rest until next / or end */
        gchar *key = g_strdup(p);
        gchar *slash = strchr(key, '/');
        if (slash) *slash = '\0';
        r->type = FT_ROUTE_CHANNEL;
        r->channel_key = key;
        return r;
    }

    if (g_strcmp0(hash, "#/library") == 0) { r->type = FT_ROUTE_LIBRARY; return r; }
    if (g_strcmp0(hash, "#/subscriptions") == 0 ||
        g_strcmp0(hash, "#/subs") == 0 ||
        g_strcmp0(hash, "#/sub") == 0) { r->type = FT_ROUTE_HOME; return r; }

    if (g_str_has_prefix(hash, "#/search")) {
        r->type = FT_ROUTE_SEARCH;
        const gchar *q = hash + 8; /* "#/search" */
        if (*q == '/') q++;
        r->search_query = g_strdup(q);
        return r;
    }

    r->type = FT_ROUTE_HOME;
    return r;
}

void
ft_router_free_route(FtRoute *route)
{
    if (!route) return;
    g_clear_pointer(&route->video_id, g_free);
    g_clear_pointer(&route->channel_key, g_free);
    g_clear_pointer(&route->playlist_id, g_free);
    g_clear_pointer(&route->search_query, g_free);
    g_free(route);
}

/* ------------------------------------------------------------------ Apply */

void
ft_router_apply_route(FtApp *app, FtRoute *route, gboolean initial)
{
    g_return_if_fail(app && route);

    (void)initial;

    if (route->type == FT_ROUTE_ISOLATED) {
        g_clear_pointer(&app->isolated_video_id, g_free);
        app->isolated_video_id = g_strdup(route->video_id);
        g_clear_pointer(&app->isolated_video_data, g_free);
        app->isolated_video_data = NULL;
        app->watch_video = NULL;
        app->active_view = FT_VIEW_ISOLATED;
        ft_app_render(app);
        return;
    }

    g_clear_pointer(&app->isolated_video_id, g_free);
    g_clear_pointer(&app->isolated_video_data, g_free);

    if (route->type == FT_ROUTE_HOME) {
        app->watch_video = NULL;
        app->active_view = FT_VIEW_HOME;
        g_clear_pointer(&app->feed_filter, g_free);
        app->feed_filter = g_strdup("all");
        g_clear_pointer(&app->search_query, g_free);
        app->search_query = g_strdup("");
        g_clear_pointer(&app->selected_channel_id, g_free);
        app->selected_channel_id = NULL;
        g_clear_pointer(&app->selected_playlist, g_free);
        app->selected_playlist = NULL;
        ft_app_render(app);
        return;
    }

    if (route->type == FT_ROUTE_LIBRARY) {
        app->watch_video = NULL;
        app->active_view = FT_VIEW_LIBRARY;
        g_clear_pointer(&app->selected_channel_id, g_free);
        app->selected_channel_id = NULL;
        g_clear_pointer(&app->selected_playlist, g_free);
        app->selected_playlist = NULL;
        ft_app_render(app);
        return;
    }

    if (route->type == FT_ROUTE_SEARCH) {
        app->watch_video = NULL;
        app->active_view = FT_VIEW_SEARCH;
        g_clear_pointer(&app->search_query, g_free);
        app->search_query = g_strdup(route->search_query ? route->search_query : "");
        g_clear_pointer(&app->selected_channel_id, g_free);
        app->selected_channel_id = NULL;
        g_clear_pointer(&app->selected_playlist, g_free);
        app->selected_playlist = NULL;
        ft_app_render(app);
        return;
    }

    /* Channel-based routes require resolving the channel */
    FtChannel *ch = ft_router_resolve_channel(app, route->channel_key);
    if (!ch) {
        app->active_view = FT_VIEW_HOME;
        ft_app_render(app);
        return;
    }
    g_clear_pointer(&app->selected_channel_id, g_free);
    app->selected_channel_id = g_strdup(ch->id);

    if (route->type == FT_ROUTE_CHANNEL) {
        app->watch_video = NULL;
        app->active_view = FT_VIEW_CHANNEL;
        g_clear_pointer(&app->selected_playlist, g_free);
        app->selected_playlist = NULL;
        g_free(app->channel_tab);
        app->channel_tab = g_strdup("videos");
        ft_app_render(app);
        return;
    }

    if (route->type == FT_ROUTE_PLAYLIST || route->type == FT_ROUTE_PLAYLIST_VIDEO) {
        GList *pls = ft_app_get_all_cached_playlists(app);
        FtPlaylist *pl = NULL;
        for (GList *l = pls; l && !pl; l = l->next) {
            FtPlaylist *p = l->data;
            if (g_strcmp0(p->id, route->playlist_id) == 0 &&
                g_strcmp0(p->channel_id, ch->id) == 0) { pl = p; break; }
        }
        if (!pl) {
            for (GList *l = pls; l && !pl; l = l->next) {
                FtPlaylist *p = l->data;
                if (g_strcmp0(p->id, route->playlist_id) == 0) { pl = p; break; }
            }
        }
        if (!pl) {
            app->active_view = FT_VIEW_CHANNEL;
            ft_app_render(app);
            return;
        }
        g_clear_pointer(&app->selected_playlist, g_free);
        app->selected_playlist = g_new0(FtPlaylist, 1);
        app->selected_playlist->id = g_strdup(pl->id);
        app->selected_playlist->title = g_strdup(pl->title);
        app->selected_playlist->channel_id = g_strdup(pl->channel_id);
        app->selected_playlist->channel_name = g_strdup(pl->channel_name);
        app->selected_playlist->thumbnail = g_strdup(pl->thumbnail);
        app->selected_playlist->video_count = pl->video_count;
        /* deep copy videos */
        for (GList *vl = pl->videos; vl; vl = vl->next) {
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

        if (route->type == FT_ROUTE_PLAYLIST) {
            app->watch_video = NULL;
            app->active_view = FT_VIEW_PLAYLIST_DETAIL;
        } else {
            /* playlist_video: play video at index (1-based) */
            guint idx = route->playlist_index;
            if (idx > 0 && idx <= g_list_length(app->selected_playlist->videos)) {
                GList *link = g_list_nth(app->selected_playlist->videos, idx - 1);
                FtVideo *vid = link ? link->data : NULL;
                if (vid) {
                    GList *all = ft_app_get_all_cached_videos(app);
                    FtVideo *found = NULL;
                    for (GList *a = all; a; a = a->next) {
                        FtVideo *av = a->data;
                        if (g_strcmp0(av->id, vid->id) == 0) { found = av; break; }
                    }
                    app->watch_video = found ? ft_video_new() : NULL;
                    if (app->watch_video) {
                        *app->watch_video = *found; /* shallow copy of owned fields — careful */
                        /* deep copy strings */
                        app->watch_video->id = g_strdup(found->id);
                        app->watch_video->title = g_strdup(found->title);
                        app->watch_video->duration = g_strdup(found->duration);
                        app->watch_video->thumbnail = g_strdup(found->thumbnail);
                        app->watch_video->channel_id = g_strdup(found->channel_id);
                        app->watch_video->channel_name = g_strdup(found->channel_name);
                        app->watch_video->description = g_strdup(found->description);
                        app->watch_video->avatar_color = g_strdup(found->avatar_color);
                        app->watch_video->initials = g_strdup(found->initials);
                    }
                }
            }
            app->active_view = FT_VIEW_WATCH;
        }
        ft_app_render(app);
        return;
    }

    if (route->type == FT_ROUTE_CHANNEL_VIDEO) {
        GList *all = ft_app_get_all_cached_videos(app);
        FtVideo *found = NULL;
        for (GList *a = all; a; a = a->next) {
            FtVideo *av = a->data;
            if (g_strcmp0(av->id, route->video_id) == 0) { found = av; break; }
        }
        app->watch_video = found ? ft_video_new() : NULL;
        if (app->watch_video && found) {
            app->watch_video->id = g_strdup(found->id);
            app->watch_video->title = g_strdup(found->title);
            app->watch_video->duration = g_strdup(found->duration);
            app->watch_video->thumbnail = g_strdup(found->thumbnail);
            app->watch_video->channel_id = g_strdup(found->channel_id);
            app->watch_video->channel_name = g_strdup(found->channel_name);
            app->watch_video->description = g_strdup(found->description);
            app->watch_video->avatar_color = g_strdup(found->avatar_color);
            app->watch_video->initials = g_strdup(found->initials);
        }
        /* Auto-attach playlist */
        app->selected_playlist = ft_app_find_playlist_for_video(app, route->video_id);
        app->active_view = FT_VIEW_WATCH;
        ft_app_render(app);
        return;
    }
}

/* ------------------------------------------------------------------ Build hash from state */

gchar *
ft_router_build_route_hash(FtApp *app)
{
    g_return_val_if_fail(app != NULL, g_strdup("#/"));

    if (app->isolated_video_id)
        return g_strdup_printf("#/v/%s", app->isolated_video_id);

    if (app->watch_video) {
        GList *chans = ft_catalog_get_subscribed_channels();
        FtChannel *ch = NULL;
        for (GList *l = chans; l; l = l->next) {
            FtChannel *c = l->data;
            if (g_strcmp0(c->id, app->watch_video->channel_id) == 0) { ch = c; break; }
        }
        const gchar *ch_key;
        if (ch) ch_key = ft_router_slugify(ch->name);
        else ch_key = app->watch_video->channel_id ? app->watch_video->channel_id : "channel";

        if (app->selected_playlist && app->selected_playlist->videos) {
            gint idx = -1;
            gint i = 0;
            for (GList *l = app->selected_playlist->videos; l; l = l->next, i++) {
                FtVideo *v = l->data;
                if (g_strcmp0(v->id, app->watch_video->id) == 0) { idx = i; break; }
            }
            if (idx >= 0)
                return g_strdup_printf("#/channel/%s/playlist/%s/video/%d",
                                       ch_key, app->selected_playlist->id, idx + 1);
        }
        return g_strdup_printf("#/channel/%s/video/%s",
                               ch_key, app->watch_video->id);
    }

    if (app->active_view == FT_VIEW_PLAYLIST_DETAIL && app->selected_playlist) {
        GList *chans = ft_catalog_get_subscribed_channels();
        FtChannel *ch = NULL;
        for (GList *l = chans; l; l = l->next) {
            FtChannel *c = l->data;
            if (g_strcmp0(c->id, app->selected_playlist->channel_id) == 0) { ch = c; break; }
        }
        const gchar *ch_key;
        if (ch) ch_key = ft_router_slugify(ch->name);
        else ch_key = app->selected_playlist->channel_id ? app->selected_playlist->channel_id : "channel";
        return g_strdup_printf("#/channel/%s/playlist/%s",
                               ch_key, app->selected_playlist->id);
    }

    if (app->active_view == FT_VIEW_CHANNEL && app->selected_channel_id) {
        GList *chans = ft_catalog_get_subscribed_channels();
        FtChannel *ch = NULL;
        for (GList *l = chans; l; l = l->next) {
            FtChannel *c = l->data;
            if (g_strcmp0(c->id, app->selected_channel_id) == 0) { ch = c; break; }
        }
        const gchar *ch_key;
        if (ch) ch_key = ft_router_slugify(ch->name);
        else ch_key = app->selected_channel_id;
        return g_strdup_printf("#/channel/%s", ch_key);
    }

    if (app->active_view == FT_VIEW_LIBRARY) return g_strdup("#/library");
    if (app->active_view == FT_VIEW_HOME) return g_strdup("#/");
    if (app->active_view == FT_VIEW_SEARCH) {
        if (app->search_query && *app->search_query)
            return g_strdup_printf("#/search/%s", app->search_query);
        return g_strdup("#/search");
    }

    return g_strdup("#/");
}

void
ft_router_sync_hash(FtApp *app)
{
    gchar *hash = ft_router_build_route_hash(app);
    /* In GTK4 we don't have a browser location bar; store the "route string"
     * in a setting so deep-links can be reconstructed on next launch. */
    FtStorage storage;
    const gchar *db_path = g_build_filename(g_get_user_config_dir(), "focustube", "focustube.ini", NULL);
    if (ft_storage_open(db_path, &storage)) {
        ft_storage_save_setting(&storage, "last_route", hash);
        ft_storage_close(&storage);
    }
    g_free((gpointer)db_path);
    g_free(hash);
}

void
ft_router_go_back(FtApp *app)
{
    if (app->watch_history_stack) {
        GList *last = g_list_last(app->watch_history_stack);
        if (last) {
            app->watch_video = last->data;
            app->watch_history_stack = g_list_delete_link(app->watch_history_stack, last);
            ft_app_render_body(app);
            ft_router_sync_hash(app);
            return;
        }
    }
    app->watch_video = NULL;
    app->active_view = FT_VIEW_HOME;
    g_clear_pointer(&app->selected_channel_id, g_free);
    app->selected_channel_id = NULL;
    g_clear_pointer(&app->selected_playlist, g_free);
    app->selected_playlist = NULL;
    ft_app_render(app);
    ft_router_sync_hash(app);
}

/* ------------------------------------------------------------------ Slug / resolve channel */

gchar *
ft_router_slugify(const gchar *str)
{
    if (!str) return g_strdup("channel");
    GString *gs = g_string_new(NULL);
    gboolean prev_dash = FALSE;
    for (const gchar *p = str; *p; p++) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_isalnum(c)) {
            g_string_append_unichar(gs, g_unichar_tolower(c));
            prev_dash = FALSE;
        } else {
            if (!prev_dash && gs->len > 0) {
                g_string_append_c(gs, '-');
                prev_dash = TRUE;
            }
        }
    }
    /* trim leading/trailing dashes */
    gchar *s = g_strdup(gs->str);
    g_string_free(gs, TRUE);
    while (*s == '-') s++;
    gchar *end = s + strlen(s) - 1;
    while (end > s && *end == '-') { *end = '\0'; end--; }
    if (*s == '\0') { g_free(s); return g_strdup("channel"); }
    return s;
}

FtChannel *
ft_router_resolve_channel(FtApp *app, const gchar *key)
{
    (void)app;
    if (!key) return NULL;
    GList *chans = ft_catalog_get_subscribed_channels();
    for (GList *l = chans; l; l = l->next) {
        FtChannel *c = l->data;
        if (g_strcmp0(c->id, key) == 0) { g_list_free(chans); return c; }
    }
    gchar *slug = ft_router_slugify(key);
    for (GList *l = chans; l; l = l->next) {
        FtChannel *c = l->data;
        gchar *cslug = ft_router_slugify(c->name);
        if (g_strcmp0(cslug, slug) == 0) {
            g_free(cslug); g_free(slug); g_list_free(chans);
            return c;
        }
        g_free(cslug);
    }
    g_free(slug);
    g_list_free(chans);
    return NULL;
}
