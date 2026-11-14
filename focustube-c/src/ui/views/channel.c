/**
 * @file ui/views/channel.c
 * Channel page — channel header (avatar, name, subscriber count) plus a
 * grid of the channel's videos. Clicking a video opens the watch page.
 */

#include <gtk/gtk.h>
#include "ui/views/channel.h"
#include "app.h"
#include "router.h"
#include "ui/widgets/video_card.h"

typedef struct {
    FtApp *app;
    GtkWidget *grid;
    gchar *channel_id;
} ChannelViewData;

static void
channel_view_data_free(gpointer user_data)
{
    ChannelViewData *d = user_data;
    g_clear_pointer(&d->channel_id, g_free);
    g_free(d);
}

static void
on_channel_back_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    ft_router_go_back(user_data);
}

static void
on_channel_card_activated(FtVideoCard *card, const gchar *video_id,
                          gpointer user_data)
{
    ChannelViewData *d = user_data;
    FtApp *app = d->app;

    /* Find the video in the channel catalog */
    FtCatalog *cat = g_hash_table_lookup(app->data_cache, d->channel_id);
    FtVideo *found = NULL;
    if (cat) {
        for (GList *l = cat->videos; l; l = l->next) {
            FtVideo *v = l->data;
            if (g_strcmp0(v->id, video_id) == 0) { found = v; break; }
        }
    }

    if (!found) {
        /* Fall back to global cache */
        GList *all = ft_app_get_all_cached_videos(app);
        for (GList *l = all; l; l = l->next) {
            FtVideo *v = l->data;
            if (g_strcmp0(v->id, video_id) == 0) { found = v; break; }
        }
        g_list_free_full(all, (GDestroyNotify)ft_video_free);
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

    g_clear_pointer(&app->selected_playlist, g_free);
    app->selected_playlist = NULL;

    app->active_view = FT_VIEW_WATCH;
    ft_app_render(app);
    ft_router_sync_hash(app);
}

GtkWidget *
ft_view_channel_new(FtApp *app, FtChannel *channel)
{
    (void)channel; /* channel resolved via app->selected_channel_id */

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_widget_set_vexpand(box, TRUE);

    ChannelViewData *d = g_new0(ChannelViewData, 1);
    d->app = app;
    d->channel_id = g_strdup(app->selected_channel_id ? app->selected_channel_id : "");

    /* Header: back button + channel info */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(header, TRUE);
    gtk_widget_set_margin_top(header, 6);
    gtk_widget_set_margin_start(header, 6);
    gtk_widget_set_margin_end(header, 6);

    GtkWidget *back = gtk_button_new_with_label("Back");
    gtk_box_append(GTK_BOX(header), back);

    /* Find channel object for display */
    FtChannel *ch = NULL;
    GList *chans = ft_catalog_get_subscribed_channels();
    for (GList *l = chans; l; l = l->next) {
        FtChannel *c = l->data;
        if (g_strcmp0(c->id, d->channel_id) == 0) { ch = c; break; }
    }
    g_list_free(chans);

    if (ch) {
        GtkWidget *avatar = gtk_label_new(ch->initials ? ch->initials : "??");
        gtk_widget_set_size_request(avatar, 36, 36);
        gtk_widget_set_halign(avatar, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(header), avatar);

        GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *name = gtk_label_new(ch->name ? ch->name : "Channel");
        gtk_widget_set_halign(name, GTK_ALIGN_START);
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
        GtkWidget *subs = gtk_label_new(ch->subscriber_count ? ch->subscriber_count : "");
        gtk_widget_set_halign(subs, GTK_ALIGN_START);
        gtk_label_set_xalign(GTK_LABEL(subs), 0);
        gtk_widget_set_opacity(subs, 0.7);
        gtk_box_append(GTK_BOX(info), name);
        gtk_box_append(GTK_BOX(info), subs);
        gtk_box_append(GTK_BOX(header), info);
    }

    g_signal_connect(back, "clicked", G_CALLBACK(on_channel_back_clicked), app);

    /* Videos grid */
    d->grid = gtk_flow_box_new();
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(d->grid), 5);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(d->grid), 2);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(d->grid), 16);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(d->grid), 12);
    gtk_widget_set_hexpand(d->grid, TRUE);
    gtk_widget_set_vexpand(d->grid, TRUE);

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(scrolled, TRUE);
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), d->grid);

    /* Populate grid from channel catalog */
    FtCatalog *cat = g_hash_table_lookup(app->data_cache, d->channel_id);
    if (cat) {
        for (GList *l = cat->videos; l; l = l->next) {
            FtVideo *v = l->data;
            GtkWidget *card = ft_video_card_new(v);
            g_signal_connect(card, "video-activated",
                             G_CALLBACK(on_channel_card_activated), d);
            gtk_flow_box_append(GTK_FLOW_BOX(d->grid), card);
        }
    }

    /* If no cached catalog yet, fetch from API */
    if (!cat || g_list_length(cat->videos) == 0) {
        ft_api_fetch_channel_videos(app, d->channel_id);
    }

    gtk_box_append(GTK_BOX(box), header);
    gtk_box_append(GTK_BOX(box), scrolled);

    g_object_set_data_full(G_OBJECT(box), "channel-data", d,
                           channel_view_data_free);

    return box;
}
