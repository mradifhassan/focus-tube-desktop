/**
 * @file ui/views/isolated.c
 * Isolated single-video page — player + title + duration + description only,
 * no feed and no recommendations (mirrors the JS isolated view).
 */

#include <gtk/gtk.h>
#include "ui/views/isolated.h"
#include "app.h"
#include "router.h"
#include "api.h"
#include "player.h"
#include "ui/widgets/seekbar.h"

#define SEEKBAR_UPDATE_MS 500

typedef struct {
    FtApp *app;
    GtkWidget *picture;
    GtkWidget *seekbar;
    GtkWidget *title_label;
    GtkWidget *desc_label;
    gulong position_timer;
    gboolean playback_started;
} IsolatedViewData;

static void
isolated_view_data_free(gpointer user_data)
{
    IsolatedViewData *d = user_data;
    if (d->position_timer > 0)
        g_source_remove(d->position_timer);
    g_free(d);
}

static gboolean
update_seekbar(gpointer user_data)
{
    IsolatedViewData *d = user_data;
    FtPlayer *player = d->app->player;
    gdouble pos = ft_player_get_position(player);
    gdouble dur = ft_player_get_duration(player);
    ft_seekbar_set_position(FT_SEEKBAR(d->seekbar), pos);
    ft_seekbar_set_duration(FT_SEEKBAR(d->seekbar), dur);
    ft_seekbar_set_buffered(FT_SEEKBAR(d->seekbar), dur);
    return G_SOURCE_CONTINUE;
}

static void
on_stream_extracted(json_object *result, const gchar *error,
                    gpointer user_data)
{
    IsolatedViewData *d = user_data;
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
        d->position_timer = g_timeout_add_seconds(1, update_seekbar, d);
    }
}

static void
on_isolated_back_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    IsolatedViewData *d = user_data;
    if (d->app->player)
        ft_player_stop(d->app->player);
    ft_router_go_back(d->app);
}

GtkWidget *
ft_view_isolated_new(FtApp *app, const gchar *video_id)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_widget_set_vexpand(box, TRUE);

    IsolatedViewData *d = g_new0(IsolatedViewData, 1);
    d->app = app;

    /* Header: back + "Isolated" tag */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(header, TRUE);
    gtk_widget_set_margin_top(header, 6);
    gtk_widget_set_margin_start(header, 6);
    gtk_widget_set_margin_end(header, 6);

    GtkWidget *tag = gtk_label_new("Isolated Video • No Suggestions");
    gtk_widget_set_halign(tag, GTK_ALIGN_START);
    gtk_widget_set_opacity(tag, 0.6);
    gtk_box_append(GTK_BOX(header), tag);

    GtkWidget *back = gtk_button_new_with_label("Back to FocusTube");
    gtk_box_append(GTK_BOX(header), back);
    g_signal_connect(back, "clicked", G_CALLBACK(on_isolated_back_clicked), d);

    /* Video picture */
    d->picture = gtk_picture_new();
    gtk_widget_set_hexpand(d->picture, TRUE);
    gtk_widget_set_vexpand(d->picture, TRUE);
    gtk_widget_set_size_request(d->picture, 640, 360);
    gtk_widget_set_margin_top(d->picture, 8);

    /* Seekbar */
    d->seekbar = ft_seekbar_new();
    gtk_widget_set_margin_top(d->seekbar, 8);

    /* Meta: title + description */
    d->title_label = gtk_label_new(app->isolated_video_data
                                       ? app->isolated_video_data->title
                                       : "Video");
    gtk_widget_set_halign(d->title_label, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(d->title_label), 0);
    gtk_widget_set_margin_top(d->title_label, 8);

    d->desc_label = gtk_label_new(app->isolated_video_data
                                      ? app->isolated_video_data->description
                                      : "");
    gtk_widget_set_halign(d->desc_label, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(d->desc_label), 0);
    gtk_label_set_wrap(GTK_LABEL(d->desc_label), TRUE);
    gtk_widget_set_margin_top(d->desc_label, 4);

    gtk_box_append(GTK_BOX(box), header);
    gtk_box_append(GTK_BOX(box), d->picture);
    gtk_box_append(GTK_BOX(box), d->seekbar);
    gtk_box_append(GTK_BOX(box), d->title_label);
    gtk_box_append(GTK_BOX(box), d->desc_label);

    g_object_set_data_full(G_OBJECT(box), "isolated-data", d,
                           isolated_view_data_free);

    /* Fetch video metadata + start playback */
    if (video_id) {
        ft_api_fetch_video_meta(app, video_id);
        ft_api_extract_stream_url(app, video_id, on_stream_extracted, d);
    }

    return box;
}
