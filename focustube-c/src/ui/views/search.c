/**
 * @file ui/views/search.c
 * Search results page — search input plus a grid of matching videos from the
 * catalog. Clicking a video opens the watch page.
 */

#include <gtk/gtk.h>
#include <string.h>
#include "ui/views/search.h"
#include "app.h"
#include "router.h"
#include "ui/widgets/video_card.h"

typedef struct {
    FtApp *app;
    GtkWidget *entry;
    GtkWidget *grid;
} SearchViewData;

static void
search_view_data_free(gpointer user_data)
{
    SearchViewData *sv = user_data;
    g_free(sv);
}

static void
on_search_card_activated(FtVideoCard *card, const gchar *video_id,
                         gpointer user_data)
{
    SearchViewData *sv = user_data;
    FtApp *app = sv->app;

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

static void
rebuild_grid(SearchViewData *sv, GList *results)
{
    /* Clear existing children */
    GtkWidget *grid = sv->grid;
    GtkFlowBoxChild *fc;
    while ((fc = gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(grid), 0))) {
        GtkWidget *widget = gtk_flow_box_child_get_child(fc);
        gtk_flow_box_remove(GTK_FLOW_BOX(grid), widget);
    }

    for (GList *l = results; l; l = l->next) {
        FtVideo *v = l->data;
        GtkWidget *card = ft_video_card_new(v);
        g_signal_connect(card, "video-activated",
                         G_CALLBACK(on_search_card_activated), sv);
        gtk_flow_box_append(GTK_FLOW_BOX(grid), card);
    }
    if (!results) {
        GtkWidget *none = gtk_label_new("No results found.");
        gtk_widget_set_halign(none, GTK_ALIGN_START);
        gtk_label_set_xalign(GTK_LABEL(none), 0);
        gtk_flow_box_append(GTK_FLOW_BOX(grid), none);
    }
}

static void
on_search_activate(GtkEntry *entry, gpointer user_data)
{
    SearchViewData *sv = user_data;
    const gchar *query = gtk_editable_get_text(GTK_EDITABLE(entry));
    if (!query || !*query) return;

    gchar *q_lower = g_strdup(query);
    g_strdown(q_lower);

    GList *all = ft_app_get_all_cached_videos(sv->app);
    GList *results = NULL;
    for (GList *l = all; l; l = l->next) {
        FtVideo *v = l->data;
        gchar *haystack = g_strdup_printf("%s %s %s",
                                          v->title ? v->title : "",
                                          v->channel_name ? v->channel_name : "",
                                          v->description ? v->description : "");
        g_strdown(haystack);
        if (g_strstr_len(haystack, -1, q_lower))
            results = g_list_append(results, v);
        g_free(haystack);
    }
    g_free(q_lower);
    g_list_free_full(all, (GDestroyNotify)ft_video_free);

    rebuild_grid(sv, results);
    /* results contains borrowed pointers; free list only */
    g_list_free(results);
}

GtkWidget *
ft_view_search_new(FtApp *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_widget_set_vexpand(box, TRUE);

    SearchViewData *sv = g_new0(SearchViewData, 1);
    sv->app = app;

    /* Search entry */
    sv->entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(sv->entry), "Search videos...");
    gtk_widget_set_hexpand(sv->entry, TRUE);
    gtk_widget_set_margin_top(sv->entry, 8);
    gtk_widget_set_margin_start(sv->entry, 8);
    gtk_widget_set_margin_end(sv->entry, 8);
    gtk_box_append(GTK_BOX(box), sv->entry);
    g_signal_connect(sv->entry, "activate", G_CALLBACK(on_search_activate), sv);

    /* Results grid */
    sv->grid = gtk_flow_box_new();
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(sv->grid), 5);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(sv->grid), 2);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(sv->grid), 16);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(sv->grid), 12);
    gtk_widget_set_hexpand(sv->grid, TRUE);
    gtk_widget_set_vexpand(sv->grid, TRUE);

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(scrolled, TRUE);
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), sv->grid);
    gtk_box_append(GTK_BOX(box), scrolled);

    g_object_set_data_full(G_OBJECT(box), "search-data", sv, search_view_data_free);

    return box;
}
