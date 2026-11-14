#ifndef FOCUSTUBE_API_H
#define FOCUSTUBE_API_H

#include <glib.h>
#include <curl/curl.h>
#include <json-c/json.h>

#include "app.h"
#include "catalog.h"

/* ------------------------------------------------------------------ Opaque request handle */
typedef struct FtApiRequest FtApiRequest;

/* Callback invoked on the main thread when a request completes.
 * result is a json_object* (borrowed) on success, NULL on error.
 * error_message is set on failure. user_data is the caller's pointer. */
typedef void (*FtApiCallback)(json_object *result, const gchar *error_message,
                              gpointer user_data);

/* ------------------------------------------------------------------ Instance rotation */
const gchar *ft_api_get_next_instance(void);   /* prefers last-working instance */
void ft_api_remember_instance(const gchar *instance);

/* ------------------------------------------------------------------ Async requests (run on GTask worker thread, callback on main) */
void ft_api_get_json(const gchar *url, FtApiCallback callback, gpointer user_data,
                     GCancellable *cancellable);

/* Race multiple Invidious instances in parallel; first success wins, others are
 * cancelled. path is e.g. "/api/v1/channels/<id>/videos". */
void ft_api_race_instances(const gchar *path, FtApiCallback callback,
                           gpointer user_data, GCancellable *cancellable);

/* ------------------------------------------------------------------ Convenience wrappers */
void ft_api_fetch_channel_videos(FtApp *app, const gchar *channel_id);
void ft_api_fetch_video_meta(FtApp *app, const gchar *video_id);
void ft_api_check_embeddable(FtApp *app, const gchar *video_id);

/* ------------------------------------------------------------------ yt-dlp stream extraction (hybrid two-tier resolver) */

/* ft_api_extract_stream_url:
 * Hybrid resolver — tries Invidious/Piped API first (primary via libcurl),
 * automatically falls back to yt-dlp (via async GSubprocess) if all Invidious
 * instances fail. The callback receives a json_object with stream info on
 * success, or NULL with an error message if both tiers fail. */
void ft_api_extract_stream_url(FtApp *app, const gchar *video_id,
                               FtApiCallback callback, gpointer user_data);

/* Direct yt-dlp-only extraction (Tier 2), used internally as the fallback path
 * and also available to callers who want to bypass Invidious entirely. */
void ft_api_extract_stream_url_ytdlp_only(FtApp *app, const gchar *video_id,
                                          FtApiCallback callback, gpointer user_data);

/* ------------------------------------------------------------------ Shutdown */
void ft_api_shutdown(void);

#endif /* FOCUSTUBE_API_H */
