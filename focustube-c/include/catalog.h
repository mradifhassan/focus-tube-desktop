#ifndef FOCUSTUBE_CATALOG_H
#define FOCUSTUBE_CATALOG_H

#include <glib.h>

/* ------------------------------------------------------------------ Core data types (mirrors renderer/src/data/*.js video objects) */
typedef struct {
    gchar *id;            /* YouTube video ID */
    gchar *title;
    gchar *duration;      /* "M:SS" formatted */
    gchar *thumbnail;     /* https://i.ytimg.com/vi/<id>/hqdefault.jpg */
    gchar *channel_id;
    gchar *channel_name;
    gchar *description;   /* carries "Subject: ..." line for classification */
    gchar *avatar_color;  /* e.g. "bg-emerald-600" */
    gchar *initials;      /* e.g. "OP", "AL" */
} FtVideo;

typedef struct {
    gchar *id;
    gchar *title;
    gchar *thumbnail;
    gchar *channel_id;
    gchar *channel_name;
    guint video_count;
    GList *videos;        /* list of FtVideo* (borrowed) */
} FtPlaylist;

typedef struct _FtChannel {
    gchar *id;
    gchar *url;
    gchar *name;
    gchar *handle;
    gchar *avatar_color;
    gchar *initials;
    gchar *subscriber_count;
    gchar *description;
} FtChannel;

void ft_channel_free(FtChannel *ch);

/* ------------------------------------------------------------------ Catalog (per channel, keyed by channel ID) */
typedef struct {
    gchar *channel_id;
    GList *videos;        /* list of FtVideo* (owned) */
    GList *playlists;     /* list of FtPlaylist* (owned) */
} FtCatalog;

/* ------------------------------------------------------------------ Related-videos engine (migrated from engine.js) */
typedef struct {
    gchar *channel_id;
    guint video_count;
    /* adjacency: video_id -> GList of neighbor video_ids (gchar*) */
    GHashTable *adjacency;
} FtRelatedEngine;

/* ------------------------------------------------------------------ Public API */

/* Built-in subscribed channels (migrated from channels.js) — returns a newly
 * allocated GList of FtChannel* that the caller must free. */
GList *ft_catalog_get_subscribed_channels(void);

/* Built-in catalog (migrated from catalog.js + per-channel catalog-*.js) —
 * returns a newly allocated GHashTable: channel_id (gchar*) -> FtCatalog* (owned). */
GHashTable *ft_catalog_get_builtin_catalog(void);

/* Related engine */
FtRelatedEngine *ft_related_engine_new(FtCatalog *catalog);
void ft_related_engine_free(FtRelatedEngine *engine);
/* Returns up to max_nodes FtVideo* (borrowed) as a GList, caller frees list not videos. */
GList *ft_related_engine_get_up_next(FtRelatedEngine *engine, const gchar *start_id, guint max_nodes);

/* Video / playlist helpers */
FtVideo *ft_video_new(void);
void ft_video_free(FtVideo *v);
FtPlaylist *ft_playlist_new(void);
void ft_playlist_free(FtPlaylist *p);
FtCatalog *ft_catalog_new(const gchar *channel_id);
void ft_catalog_free(FtCatalog *c);

/* Classification helper (Subject: line in description) */
const gchar *ft_classify_subject(const gchar *description);

#endif /* FOCUSTUBE_CATALOG_H */
