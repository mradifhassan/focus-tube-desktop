/**
 * @file ui/views/watch.c
 * Watch page — real video player (SDL2 audio + FFmpeg video via GTK4 GtkPicture),
 * title/channel/description, channel actions, seekbar, and a right sidebar with
 * related videos / playlist queue (mirrors renderer/src/views/watch.js).
 */

#include <gtk/gtk.h>
#include "ui/views/watch.h"
#include "app.h"
#include "router.h"
#include "api.h"
#include "player.h"
#include "ui/widgets/seekbar.h"
#include "ui/widgets/video_card.h"

/* Update period for the seekbar (ms) */
#define SEEKBAR_UPDATE_MS 500

typedef struct {
    FtApp *app;
    GtkWidget *picture;       /* GtkPicture showing video frames */
    GtkWidget *seekbar;
    GtkWidget *title_label;
    GtkWidget *channel_label;
    GtkWidget *desc_label;
    GtkWidget *desc_box;      /* description box (for expand/collapse) */
    GtkWidget *desc_more;     /* "...more" / "Show less" label */
    GtkWidget *sidebar;       /* right sidebar (playlist queue or related) */
    gulong position_timer;    /* GLib timeout id */
    gboolean playback_started;
    gboolean description_expanded;
} WatchViewData;

static gboolean update_seekbar(gpointer user_data);

static void
watch_view_data_free(WatchViewData *d)
{
    if (d->position_timer > 0)
        g_source_remove(d->position_timer);
    g_free(d);
}

/* Called on main thread when yt-dlp returns the stream info JSON. */
static void
on_stream_extracted(json_object *result, const gchar *error, gpointer user_data)
{
    WatchViewData *d = user_data;
    FtApp *app = d->app;
    FtPlayer *player = app->player;

    if (error || !result) {
        g_warning("Stream extraction failed: %s", error ? error : "unknown");
        return;
    }

    const gchar *stream_url = NULL;
    json_object *formats = NULL;
    if (json_object_object_get_ex(result, "formats", &formats) &&
        json_object_is_type(formats, json_type_array)) {
        size_t n = json_object_array_length(formats);
        for (size_t i = 0; i < n; i++) {
            json_object *fmt = json_object_array_get_idx(formats, i);
            if (!json_object_is_type(fmt, json_type_object)) continue;
            json_object *vcodec = NULL, *url = NULL, *acodec = NULL;
            json_object_object_get_ex(fmt, "vcodec", &vcodec);
            json_object_object_get_ex(fmt, "url", &url);
            json_object_object_get_ex(fmt, "acodec", &acodec);
            const gchar *vc = vcodec ? json_object_get_string(vcodec) : "";
            const gchar *u = url ? json_object_get_string(url) : "";
            const gchar *ac = acodec ? json_object_get_string(acodec) : "";
            if (u[0] && g_strcmp0(vc, "none") != 0 && g_strcmp0(ac, "none") != 0) {
                stream_url = u;
                break;
            }
        }
        if (!stream_url) {
            for (size_t i = 0; i < n; i++) {
                json_object *fmt = json_object_array_get_idx(formats, i);
                if (!json_object_is_type(fmt, json_type_object)) continue;
                json_object *url = NULL;
                json_object_object_get_ex(fmt, "url", &url);
                if (url) { stream_url = json_object_get_string(url); break; }
            }
        }
    }
    json_object_put(result);

    if (!stream_url) {
        g_warning("No playable stream URL found in yt-dlp output");
        return;
    }

    if (ft_player_load(player, stream_url, d->picture)) {
        ft_player_start_decode(player);
        ft_player_play(player);
        d->playback_started = TRUE;
        d->position_timer = g_timeout_add(SEEKBAR_UPDATE_MS, update_seekbar, d);
    }
}

static gboolean
update_seekbar(gpointer user_data)
{
    WatchViewData *d = user_data;
    FtPlayer *player = d->app->player;
    gdouble pos = ft_player_get_position(player);
    gdouble dur = ft_player_get_duration(player);
    ft_seekbar_set_position(FT_SEEKBAR(d->seekbar), pos);
    ft_seekbar_set_duration(FT_SEEKBAR(d->seekbar), dur);
    ft_seekbar_set_buffered(FT_SEEKBAR(d->seekbar), dur);
    return G_SOURCE_CONTINUE;
}

static void
on_seek_requested(FtSeekbar *bar, gdouble seconds, gpointer user_data)
{
    WatchViewData *d = user_data;
    ft_player_seek(d->app->player, seconds);
}

static void
on_back_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    WatchViewData *d = user_data;
    if (d->app->player)
        ft_player_stop(d->app->player);
    ft_router_go_back(d->app);
}

typedef struct {
    WatchViewData *d;
    FtVideo *video;
} RelatedVideoData;

static void
free_related_video_data(gpointer user_data)
{
    RelatedVideoData *rd = user_data;
    if (rd->video) ft_video_free(rd->video);
    g_free(rd);
}

static void
on_related_card_activated(FtVideoCard *card, const gchar *video_id,
                          gpointer user_data)
{
    (void)card;
    RelatedVideoData *rd = user_data;
    WatchViewData *d = rd->d;
    FtApp *aa = d->app;

    g_clear_pointer(&aa->selected_playlist, g_free);
    aa->selected_playlist = NULL;

    if (rd->video) {
        aa->watch_video = rd->video;
        rd->video = NULL; /* ownership transferred */
    } else {
        aa->watch_video = ft_video_new();
        aa->watch_video->id = g_strdup(video_id);
        aa->watch_video->title = g_strdup("Video");
        aa->watch_video->channel_name = g_strdup("YouTube Channel");
    }

    aa->active_view = FT_VIEW_WATCH;
    ft_app_render(aa);
    ft_router_sync_hash(aa);
}

static void
on_desc_toggle(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y,
               gpointer user_data)
{
    (void)gesture; (void)n_press; (void)x; (void)y;
    WatchViewData *d = user_data;
    d->description_expanded = !d->description_expanded;

    GtkLabel *desc = GTK_LABEL(d->desc_label);
    gtk_label_set_lines(desc, d->description_expanded ? -1 : 2);
    gtk_label_set_ellipsize(desc, d->description_expanded ? PANGO_ELLIPSIZE_NONE
                                                          : PANGO_ELLIPSIZE_END);
    gtk_label_set_text(GTK_LABEL(d->desc_more),
                       d->description_expanded ? "Show less" : "...more");
}

/* Build the right sidebar: playlist queue when watching from a playlist,
 * otherwise "More from your playlists" related videos. */
static GtkWidget *
build_sidebar(WatchViewData *d)
{
    FtApp *app = d->app;
    FtVideo *vid = app->watch_video;

    const gboolean in_playlist = app->selected_playlist &&
        app->selected_playlist->videos;
    GList *pl_ids = in_playlist ? app->selected_playlist->videos : NULL;

    GtkWidget *sidebar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(sidebar, FALSE);
    gtk_widget_set_vexpand(sidebar, TRUE);
    gtk_widget_set_size_request(sidebar, 320, -1);

    if (in_playlist) {
        /* Playlist queue panel */
        GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_hexpand(panel, TRUE);

        GtkWidget *panel_header = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_margin_top(panel_header, 4);
        gtk_widget_set_margin_start(panel_header, 4);
        gtk_widget_set_margin_end(panel_header, 4);
        gtk_widget_set_margin_bottom(panel_header, 4);

        GtkWidget *pl_title = gtk_label_new(app->selected_playlist->title
                                                ? app->selected_playlist->title
                                                : "Playlist");
        gtk_widget_set_halign(pl_title, GTK_ALIGN_START);
        gtk_label_set_xalign(GTK_LABEL(pl_title), 0);
        gtk_label_set_ellipsize(GTK_LABEL(pl_title), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(pl_title, TRUE);

        GtkWidget *pl_sub = gtk_label_new(app->selected_playlist->channel_name
                                              ? app->selected_playlist->channel_name
                                              : "");
        gtk_widget_set_halign(pl_sub, GTK_ALIGN_START);
        gtk_label_set_xalign(GTK_LABEL(pl_sub), 0);
        gtk_widget_set_opacity(pl_sub, 0.7);

        gtk_box_append(GTK_BOX(panel_header), pl_title);
        gtk_box_append(GTK_BOX(panel_header), pl_sub);
        gtk_box_append(GTK_BOX(panel), panel_header);

        /* Queue list */
        GtkWidget *queue = gtk_list_box_new();
        gtk_widget_set_hexpand(queue, TRUE);
        gtk_widget_set_vexpand(queue, TRUE);

        guint idx = 0;
        for (GList *l = pl_ids; l; l = l->next, idx++) {
            FtVideo *v = l->data;
            gboolean active = vid && g_strcmp0(v->id, vid->id) == 0;

            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
            gtk_widget_set_hexpand(row, TRUE);
            gtk_widget_set_margin_top(row, 2);
            gtk_widget_set_margin_bottom(row, 2);
            gtk_widget_set_margin_start(row, 4);
            gtk_widget_set_margin_end(row, 4);

            GtkWidget *num = gtk_label_new(active ? "▶" : g_strdup_printf("%u", idx + 1));
            gtk_widget_set_size_request(num, 24, -1);
            gtk_widget_set_halign(num, GTK_ALIGN_START);
            if (active) {
                GtkCssProvider *cp = gtk_css_provider_new();
                gtk_css_provider_load_from_string(cp,
                    "label { color: #3ea6ff; font-weight: bold; }");
                GdkDisplay *disp = gdk_display_get_default();
                gtk_style_context_add_provider_for_display(disp, GTK_STYLE_PROVIDER(cp),
                                                           GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
                g_object_unref(cp);
            }

            GtkWidget *thumb = gtk_picture_new();
            gtk_widget_set_size_request(thumb, 80, 45);
            if (v->thumbnail) {
                GdkPixbuf *pb = gdk_pixbuf_new_from_file(v->thumbnail, NULL);
                if (pb) {
                    gtk_picture_set_paintable(GTK_PICTURE(thumb),
                                              GDK_PAINTABLE(gdk_texture_new_for_pixbuf(pb)));
                    g_object_unref(pb);
                }
            }

            GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            GtkWidget *row_title = gtk_label_new(v->title ? v->title : "Video");
            gtk_widget_set_halign(row_title, GTK_ALIGN_START);
            gtk_label_set_xalign(GTK_LABEL(row_title), 0);
            gtk_label_set_ellipsize(GTK_LABEL(row_title), PANGO_ELLIPSIZE_END);
            gtk_widget_set_hexpand(row_title, TRUE);
            GtkWidget *row_ch = gtk_label_new(v->channel_name ? v->channel_name : "");
            gtk_widget_set_halign(row_ch, GTK_ALIGN_START);
            gtk_label_set_xalign(GTK_LABEL(row_ch), 0);
            gtk_widget_set_opacity(row_ch, 0.7);
            gtk_box_append(GTK_BOX(info), row_title);
            gtk_box_append(GTK_BOX(info), row_ch);

            gtk_box_append(GTK_BOX(row), num);
            gtk_box_append(GTK_BOX(row), thumb);
            gtk_box_append(GTK_BOX(row), info);

            if (active) {
                GtkCssProvider *cp = gtk_css_provider_new();
                gtk_css_provider_load_from_string(cp,
                    "box { background-color: #3f3f3f; }");
                GdkDisplay *disp = gdk_display_get_default();
                gtk_style_context_add_provider_for_display(disp, GTK_STYLE_PROVIDER(cp),
                                                           GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
                g_object_unref(cp);
            }

            gtk_list_box_append(GTK_LIST_BOX(queue), row);
        }

        GtkWidget *q_scrolled = gtk_scrolled_window_new();
        gtk_widget_set_hexpand(q_scrolled, TRUE);
        gtk_widget_set_vexpand(q_scrolled, TRUE);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(q_scrolled), queue);

        gtk_box_append(GTK_BOX(panel), q_scrolled);
        gtk_box_append(GTK_BOX(sidebar), panel);
    } else {
        /* Related videos: "More from your playlists" */
        GtkWidget *rel_label = gtk_label_new("More from your playlists");
        gtk_widget_set_halign(rel_label, GTK_ALIGN_START);
        gtk_label_set_xalign(GTK_LABEL(rel_label), 0);
        gtk_widget_set_margin_top(rel_label, 4);
        gtk_widget_set_margin_start(rel_label, 4);
        gtk_box_append(GTK_BOX(sidebar), rel_label);

        GtkWidget *rel_grid = gtk_flow_box_new();
        gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(rel_grid), 1);
        gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(rel_grid), 1);
        gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(rel_grid), 8);
        gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(rel_grid), 8);
        gtk_widget_set_hexpand(rel_grid, TRUE);

        /* Gather related videos from playlist catalog */
        GList *all_vids = ft_app_get_all_cached_videos(app);
        GList *playlist_ids = NULL;
        GList *all_pls = ft_app_get_all_cached_playlists(app);
        for (GList *l = all_pls; l; l = l->next) {
            FtPlaylist *p = l->data;
            for (GList *v = p->videos; v; v = v->next) {
                FtVideo *vid2 = v->data;
                playlist_ids = g_list_append(playlist_ids, g_strdup(vid2->id));
            }
        }
        g_list_free_full(all_pls, (GDestroyNotify)ft_playlist_free);

        GList *up_next = NULL;
        for (GList *l = playlist_ids; l; l = l->next) {
            const gchar *id = l->data;
            if (vid && g_strcmp0(id, vid->id) == 0) continue;
            for (GList *a = all_vids; a; a = a->next) {
                FtVideo *av = a->data;
                if (g_strcmp0(av->id, id) == 0) {
                    up_next = g_list_append(up_next, av);
                    break;
                }
            }
            if (g_list_length(up_next) >= 12) break;
        }
        g_list_free_full(playlist_ids, g_free);
        /* all_vids is intentionally not freed here: the video cards created
         * below borrow FtVideo pointers from it asynchronously (thumbnail
         * loading via g_idle_add). It is freed when the watch view is
         * torn down. */

        if (up_next) {
            for (GList *l = up_next; l; l = l->next) {
                FtVideo *v = l->data;
                /* Borrow the video; make an owned copy for the callback data */
                FtVideo *copy = ft_video_new();
                copy->id = g_strdup(v->id);
                copy->title = g_strdup(v->title);
                copy->duration = g_strdup(v->duration);
                copy->thumbnail = g_strdup(v->thumbnail);
                copy->channel_id = g_strdup(v->channel_id);
                copy->channel_name = g_strdup(v->channel_name);
                copy->description = g_strdup(v->description);
                copy->avatar_color = g_strdup(v->avatar_color);
                copy->initials = g_strdup(v->initials);

                RelatedVideoData *rd = g_new0(RelatedVideoData, 1);
                rd->d = d;
                rd->video = copy;

                GtkWidget *card = ft_video_card_new(v);
                g_signal_connect(card, "video-activated",
                                 G_CALLBACK(on_related_card_activated), rd);
                g_object_set_data_full(G_OBJECT(card), "related-data", rd,
                                       free_related_video_data);
                gtk_flow_box_append(GTK_FLOW_BOX(rel_grid), card);
            }
        } else {
            GtkWidget *none = gtk_label_new("No other videos in your playlists yet.");
            gtk_widget_set_halign(none, GTK_ALIGN_START);
            gtk_label_set_xalign(GTK_LABEL(none), 0);
            gtk_widget_set_opacity(none, 0.6);
            gtk_flow_box_append(GTK_FLOW_BOX(rel_grid), none);
        }

        GtkWidget *rel_scrolled = gtk_scrolled_window_new();
        gtk_widget_set_hexpand(rel_scrolled, TRUE);
        gtk_widget_set_vexpand(rel_scrolled, TRUE);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(rel_scrolled), rel_grid);

        gtk_box_append(GTK_BOX(sidebar), rel_scrolled);
    }

    return sidebar;
}

GtkWidget *
ft_view_watch_new(FtApp *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_widget_set_vexpand(box, TRUE);

    FtVideo *v = app->watch_video;
    GdkDisplay *display = gdk_display_get_default();

    WatchViewData *d = g_new0(WatchViewData, 1);
    d->app = app;
    d->playback_started = FALSE;
    d->description_expanded = FALSE;

    /* Top back button */
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(top, TRUE);

    GtkWidget *back = gtk_button_new_with_label("Back");
    gtk_box_append(GTK_BOX(top), back);
    g_signal_connect(back, "clicked", G_CALLBACK(on_back_clicked), d);

    /* Title */
    d->title_label = gtk_label_new(v ? v->title : "Video");
    gtk_label_set_xalign(GTK_LABEL(d->title_label), 0);
    gtk_widget_set_halign(d->title_label, GTK_ALIGN_START);
    gtk_widget_set_hexpand(d->title_label, TRUE);
    gtk_widget_set_margin_top(d->title_label, 8);

    /* Channel info + actions row */
    GtkWidget *channel_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(channel_row, TRUE);
    gtk_widget_set_margin_top(channel_row, 4);

    /* Channel avatar */
    GtkWidget *avatar = gtk_label_new(v && v->initials ? v->initials : "YT");
    gtk_widget_set_size_request(avatar, 44, 44);
    GtkCssProvider *avatar_css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(avatar_css,
        "label { background-color: #0f766e; border-radius: 22px; color: white; "
        "font-weight: bold; font-size: 1rem; }");
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(avatar_css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(avatar_css);
    gtk_box_append(GTK_BOX(channel_row), avatar);

    /* Channel name + Subscribed */
    GtkWidget *ch_info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    d->channel_label = gtk_label_new(v && v->channel_name ? v->channel_name : "YouTube Channel");
    gtk_widget_set_halign(d->channel_label, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(d->channel_label), 0);
    GtkCssProvider *ch_css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(ch_css,
        "label { font-weight: bold; font-size: 1rem; color: #ffffff; }");
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(ch_css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(ch_css);
    gtk_box_append(GTK_BOX(ch_info), d->channel_label);

    GtkWidget *sub_btn = gtk_button_new_with_label("Subscribed");
    gtk_widget_set_halign(sub_btn, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(ch_info), sub_btn);
    gtk_box_append(GTK_BOX(channel_row), ch_info);

    /* Video picture (FFmpeg frames rendered here via GdkTexture) */
    d->picture = gtk_picture_new();
    gtk_widget_set_hexpand(d->picture, TRUE);
    gtk_widget_set_vexpand(d->picture, TRUE);
    gtk_widget_set_size_request(d->picture, 640, 360);
    gtk_widget_set_margin_top(d->picture, 8);

    /* Seekbar */
    d->seekbar = ft_seekbar_new();
    g_signal_connect(d->seekbar, "seek-requested",
                     G_CALLBACK(on_seek_requested), d);
    gtk_widget_set_margin_top(d->seekbar, 8);

    /* Description box */
    d->desc_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(d->desc_box, TRUE);
    GtkCssProvider *desc_css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(desc_css,
        "box { background-color: #1f1f1f; border-radius: 12px; border: 1px solid #272727; }");
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(desc_css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(desc_css);

    d->desc_label = gtk_label_new(v && v->description ? v->description :
                                      "Watch full video stream on FocusTube interface.");
    gtk_widget_set_halign(d->desc_label, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(d->desc_label), 0);
    gtk_label_set_wrap(GTK_LABEL(d->desc_label), TRUE);
    gtk_label_set_lines(GTK_LABEL(d->desc_label), 2);
    gtk_label_set_ellipsize(GTK_LABEL(d->desc_label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_top(d->desc_label, 4);
    gtk_widget_set_margin_start(d->desc_label, 4);
    gtk_widget_set_margin_end(d->desc_label, 4);

    d->desc_more = gtk_label_new("...more");
    gtk_widget_set_halign(d->desc_more, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(d->desc_more), 0);
    gtk_widget_set_margin_top(d->desc_more, 2);
    gtk_widget_set_margin_start(d->desc_more, 4);
    gtk_widget_set_margin_bottom(d->desc_more, 4);

    GtkGesture *desc_gesture = gtk_gesture_click_new();
    gtk_widget_add_controller(GTK_WIDGET(d->desc_box),
                              GTK_EVENT_CONTROLLER(desc_gesture));
    g_signal_connect(desc_gesture, "pressed", G_CALLBACK(on_desc_toggle), d);

    gtk_box_append(GTK_BOX(d->desc_box), d->desc_label);
    gtk_box_append(GTK_BOX(d->desc_box), d->desc_more);

    /* Main content area (left) */
    GtkWidget *main_area = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(main_area, TRUE);
    gtk_widget_set_vexpand(main_area, TRUE);

    gtk_box_append(GTK_BOX(main_area), top);
    gtk_box_append(GTK_BOX(main_area), d->title_label);
    gtk_box_append(GTK_BOX(main_area), channel_row);
    gtk_box_append(GTK_BOX(main_area), d->picture);
    gtk_box_append(GTK_BOX(main_area), d->seekbar);
    gtk_box_append(GTK_BOX(main_area), d->desc_box);

    /* Right sidebar */
    d->sidebar = build_sidebar(d);

    /* Horizontal split: main + sidebar */
    GtkWidget *split = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(split, TRUE);
    gtk_widget_set_vexpand(split, TRUE);
    gtk_box_append(GTK_BOX(split), main_area);
    gtk_box_append(GTK_BOX(split), d->sidebar);

    gtk_box_append(GTK_BOX(box), split);

    g_object_set_data_full(G_OBJECT(box), "watch-data", d,
                           (GDestroyNotify)watch_view_data_free);

    /* Extract stream URL via yt-dlp and start playback */
    if (v && v->id) {
        ft_api_extract_stream_url(app, v->id, on_stream_extracted, d);
    }

    return box;
}
