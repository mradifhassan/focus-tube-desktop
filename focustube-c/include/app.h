#ifndef FOCUSTUBE_APP_H
#define FOCUSTUBE_APP_H

#include <gtk/gtk.h>
#include <glib.h>

struct _FtPlayer;
typedef struct _FtPlayer FtPlayer;

#include "config.h"
#include "storage.h"
#include "catalog.h"
#include "router.h"
#include "api.h"

/* ------------------------------------------------------------------ View types */
typedef enum {
    FT_VIEW_HOME,
    FT_VIEW_CHANNEL,
    FT_VIEW_LIBRARY,
    FT_VIEW_PLAYLIST_DETAIL,
    FT_VIEW_SEARCH,
    FT_VIEW_WATCH,
    FT_VIEW_ISOLATED,
} FtView;

/* ------------------------------------------------------------------ App state (mirrors FreeTubeApp) */
typedef struct _FtApp {
    /* Application & window */
    GtkApplication *app;
    GtkApplicationWindow *window;
    GtkWidget *stack;           /* GtkStack for view switching */
    GtkWidget *search_entry;
    GtkWidget *body_scrolled;   /* main scrollable content */
    GtkWidget *main_box;        /* root box: headerbar + workspace */
    gboolean sidebar_expanded;
    gboolean is_mobile;

    /* View state */
    FtView active_view;
    gchar *selected_channel_id;
    FtCatalog *selected_channel_catalog;   /* borrowed, not owned */
    FtPlaylist *selected_playlist;         /* borrowed */
    gchar *channel_tab;   /* "videos" | "playlists" | "about" */
    gchar *search_query;
    gchar *feed_filter;   /* "all" | "playlists" | "science" | "tech" */

    /* Player stack */
    FtVideo *watch_video;           /* owned */
    GList *watch_history_stack;     /* list of FtVideo* (borrowed refs) */
    gboolean description_expanded;

    /* Native-style playlist state */
    gboolean playlist_autoplay;
    gboolean playlist_repeat;
    gboolean playlist_shuffle;

    /* Data cache */
    GHashTable *data_cache;         /* channel_id (gchar*) -> FtCatalog* (owned) */
    guint data_revision;
    GList *all_videos_cache;        /* list of FtVideo* (borrowed) */
    guint all_videos_rev;
    GList *all_playlists_cache;     /* list of FtPlaylist* (borrowed) */
    guint all_playlists_rev;

    /* Modals */
    gboolean show_user_modal;
    gchar *user_name;
    gboolean privacy_shield;

    /* Isolated single-video route */
    gchar *isolated_video_id;
    FtVideo *isolated_video_data;   /* owned */

    /* Related-video engines per channel (id -> FtRelatedEngine*) */
    GHashTable *related_engines;

    /* Pagination state */
    guint grid_rendered;
    GList *(*grid_get_list)(void);  /* callback to get current list */

    /* yt-dlp worker state */
    GPid yt_dlp_pid;
    gint yt_dlp_stdout_fd;
    GSource *yt_dlp_source;

    /* Media player */
    FtPlayer *player;
} FtApp;

/* ------------------------------------------------------------------ Lifecycle */
gint ft_app_run(int argc, char **argv);
void ft_app_quit(FtApp *app);
void ft_app_render(FtApp *app);
void ft_app_render_body(FtApp *app);
void ft_app_scroll_main_to_top(FtApp *app, gboolean instant);

/* ------------------------------------------------------------------ Data helpers */
void ft_app_bump_revision(FtApp *app);
GList *ft_app_get_all_cached_videos(FtApp *app);
GList *ft_app_get_all_cached_playlists(FtApp *app);
FtPlaylist *ft_app_find_playlist_for_video(FtApp *app, const gchar *video_id);
const gchar *ft_app_classify_video_subject(FtApp *app, FtVideo *video);

/* ------------------------------------------------------------------ Init */
void ft_app_init(FtApp *app);
void ft_app_free(FtApp *app);

/* Global app pointer for callbacks */
extern FtApp *g_app;

#endif /* FOCUSTUBE_APP_H */
