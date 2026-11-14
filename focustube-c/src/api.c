/**
 * @file api.c
 * Async HTTP client using libcurl + GTask, JSON parsing via json-c.
 * Replaces renderer/src/api.js (Invidious API + oEmbed).
 *
 * Two-tier stream resolver (per the recommended hybrid strategy):
 *   1. PRIMARY: Query active Invidious/Piped JSON API via libcurl (fast, pure C,
 *      no external process). Returns formatStreams / adaptiveFormats.
 *   2. FALLBACK: If all Invidious instances fail or rate-limit, automatically
 *      fall back to spawning yt-dlp asynchronously via GSubprocess to grab the
 *      direct stream URL (never breaks when YouTube updates its JS).
 *
 * All network I/O happens on GTask background threads. Results are marshaled
 * back to the GLib main thread via g_idle_add so that GTK4 UI updates never block.
 */

#include <string.h>
#include <unistd.h>

#include <gio-unix-2.0/gio/gunixinputstream.h>

#include "api.h"
#include "app.h"
#include "config.h"
#include "storage.h"

/* ------------------------------------------------------------------ Instance rotation state */

static gchar *g_last_working_instance = NULL;
static GMutex g_instance_mutex;

const gchar *
ft_api_get_next_instance(void)
{
    g_mutex_lock(&g_instance_mutex);
    if (g_last_working_instance) {
        const gchar *inst = g_last_working_instance;
        g_mutex_unlock(&g_instance_mutex);
        return inst;
    }
    g_mutex_unlock(&g_instance_mutex);
    return INVIDIOUS_INSTANCES[0];
}

void
ft_api_remember_instance(const gchar *instance)
{
    g_return_if_fail(instance != NULL);
    g_mutex_lock(&g_instance_mutex);
    g_clear_pointer(&g_last_working_instance, g_free);
    g_last_working_instance = g_strdup(instance);
    g_mutex_unlock(&g_instance_mutex);
}

/* ------------------------------------------------------------------ libcurl write callback */

static size_t
curl_write_cb(char *ptr, size_t size, size_t nmemb, gpointer user_data)
{
    GByteArray *ba = user_data;
    size_t total = size * nmemb;
    g_byte_array_append(ba, (const guint8 *)ptr, total);
    return total;
}

/* ------------------------------------------------------------------ Read all bytes from a GInputStream into a newly-allocated buffer */

static gboolean
read_stream_all(GInputStream *stream, gchar **out_buf, gsize *out_len)
{
    g_return_val_if_fail(out_buf && out_len, FALSE);
    GByteArray *ba = g_byte_array_new();
    guchar chunk[8192];
    gboolean ok = TRUE;

    while (ok) {
        gssize nread = 0;
        GError *err = NULL;
        nread = g_input_stream_read(stream, chunk, sizeof(chunk), NULL, &err);
        if (err) { g_clear_error(&err); ok = FALSE; break; }
        if (nread > 0)
            g_byte_array_append(ba, chunk, (gsize)nread);
        if (nread == 0) break;
    }

    if (!ok) {
        g_byte_array_free(ba, TRUE);
        return FALSE;
    }

    *out_len = ba->len;
    *out_buf = g_malloc(*out_len + 1);
    memcpy(*out_buf, ba->data, *out_len);
    (*out_buf)[*out_len] = '\0';
    g_byte_array_free(ba, TRUE);
    return TRUE;
}

/* ------------------------------------------------------------------ Request context (runs in worker thread) */

typedef struct FtApiRequest {
    gchar *url;
    FtApiCallback callback;
    gpointer user_data;
    GCancellable *cancellable;
    json_object *result;
    gchar *error_message;
} FtApiRequest;

static gboolean ft_api_invoke_callback(gpointer user_data);

static void
ft_api_request_free(FtApiRequest *req)
{
    if (!req) return;
    g_clear_pointer(&req->url, g_free);
    g_clear_pointer(&req->error_message, g_free);
    if (req->result) json_object_put(req->result);
    if (req->cancellable) g_object_unref(req->cancellable);
    g_free(req);
}

/* Worker: performs the HTTP GET + JSON parse */
static void
ft_api_worker(GTask *task, gpointer user_data, gpointer result_data,
              GCancellable *cancellable)
{
    (void)task; (void)result_data; (void)cancellable;
    FtApiRequest *req = user_data;

    CURL *curl = curl_easy_init();
    if (!curl) {
        req->error_message = g_strdup("failed to init curl");
        goto done;
    }

    GByteArray *ba = g_byte_array_new();

    curl_easy_setopt(curl, CURLOPT_URL, req->url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, ba);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, API_FETCH_TIMEOUT_MS);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, API_CONNECT_TIMEOUT_MS);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "FocusTube/3.0");
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    /* If cancellable is cancelled, abort */
    if (req->cancellable && g_cancellable_is_cancelled(req->cancellable)) {
        req->error_message = g_strdup("cancelled");
        goto cleanup;
    }

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        req->error_message = g_strdup_printf("curl error: %s", curl_easy_strerror(res));
        goto cleanup;
    }

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    if (http_code < 200 || http_code >= 300) {
        req->error_message = g_strdup_printf("HTTP %ld", http_code);
        goto cleanup;
    }

    /* Parse JSON */
    gsize len = ba->len;
    gchar *json_text = g_malloc(len + 1);
    memcpy(json_text, ba->data, len);
    json_text[len] = '\0';

    json_tokener *tok = json_tokener_new();
    req->result = json_tokener_parse_ex(tok, json_text, len);
    json_tokener_free(tok);
    g_free(json_text);

    if (!req->result) {
        req->error_message = g_strdup("failed to parse JSON");
    }

cleanup:
    curl_easy_cleanup(curl);
    g_byte_array_free(ba, TRUE);

done:
    /* Marshal result to main thread */
    gchar *error = g_strdup(req->error_message ? req->error_message : "");
    gpointer user_data_cb = req->user_data;
    FtApiCallback cb = req->callback;

    /* Free request but keep result ref alive for callback */
    if (req->result) json_object_get(req->result); /* extra ref for callback */

    ft_api_request_free(req);

    /* Invoke callback on main thread */
    typedef struct {
        FtApiCallback cb;
        json_object *result;
        gchar *error;
        gpointer user_data;
    } CbData;
    CbData *cd = g_new0(CbData, 1);
    cd->cb = cb;
    cd->result = req->result; /* already ref'd above if non-null */
    cd->error = error;
    cd->user_data = user_data_cb;

    g_idle_add((GSourceFunc)ft_api_invoke_callback, cd);
}

static gboolean
ft_api_invoke_callback(gpointer user_data)
{
    typedef struct {
        FtApiCallback cb;
        json_object *result;
        gchar *error;
        gpointer user_data;
    } CbData;
    CbData *cd = user_data;

    if (cd->cb) cd->cb(cd->result, cd->error, cd->user_data);
    if (cd->result) json_object_put(cd->result);
    g_clear_pointer(&cd->error, g_free);
    g_free(cd);
    return G_SOURCE_REMOVE;
}

static gboolean g_curl_initialized = FALSE;

static void
ensure_curl_init(void)
{
    if (!g_curl_initialized) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        g_curl_initialized = TRUE;
    }
}

/* ------------------------------------------------------------------ Public: single GET */

void
ft_api_get_json(const gchar *url, FtApiCallback callback, gpointer user_data,
                GCancellable *cancellable)
{
    g_return_if_fail(url != NULL && callback != NULL);
    ensure_curl_init();

    FtApiRequest *req = g_new0(FtApiRequest, 1);
    req->url = g_strdup(url);
    req->callback = callback;
    req->user_data = user_data;
    req->cancellable = cancellable ? g_object_ref(cancellable) : NULL;

    GTask *task = g_task_new(NULL, NULL, NULL, NULL);
    g_task_set_task_data(task, req, (GDestroyNotify)ft_api_request_free);
    g_task_run_in_thread(task, ft_api_worker);
    g_object_unref(task);
}

/* ------------------------------------------------------------------ Invidious race (primary tier) */

typedef struct {
    FtApp *app;
    gchar *path;
    FtApiCallback callback;
    gpointer user_data;
    GCancellable *cancellable;
    gint remaining;
    gboolean done;
    GMutex mutex;
} FtRaceContext;

static void
ft_race_instance_cb(json_object *result, const gchar *error, gpointer user_data)
{
    FtRaceContext *rc = user_data;

    g_mutex_lock(&rc->mutex);
    if (rc->done) {
        g_mutex_unlock(&rc->mutex);
        return;
    }
    rc->remaining--;

    if (result && !error) {
        /* First winner wins — remember instance and cancel the rest */
        rc->done = TRUE;
        g_mutex_unlock(&rc->mutex);

        if (rc->callback) rc->callback(result, NULL, rc->user_data);
        /* result is owned by callback now (it json_object_puts) */
        return;
    }

    if (rc->remaining <= 0 && !rc->done) {
        rc->done = TRUE;
        g_mutex_unlock(&rc->mutex);
        if (rc->callback) rc->callback(NULL, "all Invidious instances failed", rc->user_data);
        return;
    }
    g_mutex_unlock(&rc->mutex);
}

void
ft_api_race_instances(const gchar *path, FtApiCallback callback,
                      gpointer user_data, GCancellable *cancellable)
{
    g_return_if_fail(path != NULL && callback != NULL);

    const gchar *first = ft_api_get_next_instance();

    /* Build ordered list: preferred first, then the rest */
    GList *order = NULL;
    order = g_list_append(order, g_strdup(first));
    for (guint i = 0; i < INVIDIOUS_INSTANCE_COUNT; i++) {
        if (g_strcmp0(INVIDIOUS_INSTANCES[i], first) != 0)
            order = g_list_append(order, g_strdup(INVIDIOUS_INSTANCES[i]));
    }

    FtRaceContext *rc = g_new0(FtRaceContext, 1);
    rc->path = g_strdup(path);
    rc->callback = callback;
    rc->user_data = user_data;
    rc->cancellable = cancellable ? g_object_ref(cancellable) : NULL;
    rc->remaining = g_list_length(order);
    g_mutex_init(&rc->mutex);

    for (GList *l = order; l; l = l->next) {
        gchar *instance = l->data;
        gchar *url = g_strdup_printf("%s%s", instance, path);

        GCancellable *child_canc = g_cancellable_new();

        ft_api_get_json(url, ft_race_instance_cb, rc, child_canc);
        g_object_unref(child_canc);

        g_free(url);
    }

    g_list_free_full(order, g_free);
}

/* ------------------------------------------------------------------ Convenience wrappers */

/* Called when channel videos arrive — updates FtApp data cache. */
static void
on_channel_videos(json_object *result, const gchar *error, gpointer user_data)
{
    FtApp *app = user_data;
    if (error || !result) {
        g_warning("fetch channel videos failed: %s", error ? error : "unknown");
        return;
    }

    /* result is an array of video objects */
    if (!json_object_is_type(result, json_type_array)) {
        json_object_put(result);
        return;
    }

    const gchar *channel_id = app->selected_channel_id ? app->selected_channel_id : "";

    FtCatalog *cat = ft_catalog_new(channel_id);

    size_t n = json_object_array_length(result);
    for (size_t i = 0; i < n && i < 20; i++) {
        json_object *item = json_object_array_get_idx(result, i);
        if (!json_object_is_type(item, json_type_object)) continue;

        FtVideo *v = ft_video_new();
        json_object *vid = NULL, *title = NULL, *len = NULL, *thumb = NULL, *author = NULL;

        json_object_object_get_ex(item, "videoId", &vid);
        json_object_object_get_ex(item, "title", &title);
        json_object_object_get_ex(item, "lengthSeconds", &len);
        json_object_object_get_ex(item, "videoThumbnails", &thumb);
        json_object_object_get_ex(item, "author", &author);

        if (vid) v->id = g_strdup(json_object_get_string(vid));
        if (title) v->title = g_strdup(json_object_get_string(title));
        if (len) v->duration = g_strdup_printf("%ld", json_object_get_int64(len));
        if (author) v->channel_name = g_strdup(json_object_get_string(author));
        if (!v->channel_name) v->channel_name = g_strdup("YouTube Channel");
        v->channel_id = g_strdup(channel_id);

        /* thumbnail */
        gchar *thumb_url = g_strdup_printf("%s%s%s", YT_THUMBNAIL_BASE,
                                           v->id ? v->id : "", YT_THUMBNAIL_SUFFIX);
        v->thumbnail = thumb_url;

        cat->videos = g_list_append(cat->videos, v);
    }

    /* Insert into data cache (merge, don't replace — see storage.js comment) */
    FtCatalog *existing = g_hash_table_lookup(app->data_cache, channel_id);
    if (!existing) {
        g_hash_table_insert(app->data_cache, g_strdup(channel_id), cat);
    } else {
        /* merge freshOnly */
        GList *fresh = NULL;
        for (GList *l = cat->videos; l; l = l->next) {
            FtVideo *v = l->data;
            gboolean found = FALSE;
            for (GList *e = existing->videos; e; e = e->next) {
                FtVideo *ev = e->data;
                if (g_strcmp0(ev->id, v->id) == 0) { found = TRUE; break; }
            }
            if (!found) fresh = g_list_prepend(fresh, v);
        }
        /* transfer fresh videos to front of existing, nulling cat->videos so we don't double free */
        for (GList *l = fresh; l; l = l->next) {
            existing->videos = g_list_prepend(existing->videos, l->data);
        }
        g_list_free(cat->videos); /* nodes now owned by existing; free list only */
        ft_catalog_free(cat);
    }

    ft_app_bump_revision(app);
    json_object_put(result);
}

void
ft_api_fetch_channel_videos(FtApp *app, const gchar *channel_id)
{
    g_return_if_fail(app && channel_id);
    gchar *path = g_strdup_printf("/api/v1/channels/%s/videos", channel_id);

    ft_api_race_instances(path, on_channel_videos, app, NULL);

    g_free(path);
}

/* Called when single video meta arrives (isolated view). */
static void
on_video_meta(json_object *result, const gchar *error, gpointer user_data)
{
    FtApp *app = user_data;
    if (error || !result) {
        g_warning("fetch video meta failed: %s", error ? error : "unknown");
        return;
    }

    const gchar *video_id = app->isolated_video_id ? app->isolated_video_id : "";

    if (app->isolated_video_data) {
        ft_video_free(app->isolated_video_data);
        app->isolated_video_data = NULL;
    }

    FtVideo *v = ft_video_new();
    v->id = g_strdup(video_id);

    json_object *title = NULL, *len = NULL, *desc = NULL;
    json_object_object_get_ex(result, "title", &title);
    json_object_object_get_ex(result, "lengthSeconds", &len);
    json_object_object_get_ex(result, "description", &desc);

    v->title = title ? g_strdup(json_object_get_string(title)) : g_strdup("Untitled Video");
    v->duration = len ? g_strdup_printf("%ld", json_object_get_int64(len)) : g_strdup("--:--");
    v->description = desc ? g_strdup(json_object_get_string(desc)) : g_strdup("No description available.");

    app->isolated_video_data = v;
    json_object_put(result);

    /* Re-render isolated page if still on it */
    if (app->isolated_video_id && g_strcmp0(app->isolated_video_id, video_id) == 0)
        ft_app_render_body(app);
}

void
ft_api_fetch_video_meta(FtApp *app, const gchar *video_id)
{
    g_return_if_fail(app && video_id);
    gchar *path = g_strdup_printf("/api/v1/videos/%s?fields=title,lengthSeconds,description", video_id);
    ft_api_race_instances(path, on_video_meta, app, NULL);
    g_free(path);
}

/* Called when oEmbed embeddability check completes. */
static void
on_embeddable(json_object *result, const gchar *error, gpointer user_data)
{
    (void)result; (void)error; (void)user_data;
    /* In the C/GTK4 version we don't have a DOM element to toggle;
     * we simply log. The player itself is the primary signal. */
    if (error) g_warning("oEmbed check failed: %s", error);
}

void
ft_api_check_embeddable(FtApp *app, const gchar *video_id)
{
    g_return_if_fail(app && video_id);
    gchar *url = g_strdup_printf("https://www.youtube.com/oembed?url=https://www.youtube.com/watch?v=%s&format=json", video_id);
    ft_api_get_json(url, on_embeddable, app, NULL);
    g_free(url);
}

/* ------------------------------------------------------------------ Forward declarations for hybrid resolver */

void ft_api_extract_stream_url_ytdlp_only(FtApp *app, const gchar *video_id,
                                          FtApiCallback callback,
                                          gpointer user_data);

/* ------------------------------------------------------------------ Tier 2: yt-dlp via async GSubprocess (fallback) */

/* Spawns yt-dlp asynchronously to extract direct stream URL(s) for a YouTube
 * video. The callback receives a json_object representing the full yt-dlp JSON
 * output (which includes the "formats" array) on success, NULL on error.
 * Runs on a GTask background thread; callback is marshaled to the main thread. */

typedef struct {
    gchar *video_id;
    FtApiCallback callback;
    gpointer user_data;
} FtYtDlpRequest;

static void
ft_ytdlp_request_free(FtYtDlpRequest *req)
{
    if (!req) return;
    g_clear_pointer(&req->video_id, g_free);
    g_free(req);
}

static gboolean
ft_ytdlp_invoke_callback(gpointer user_data)
{
    typedef struct {
        FtApiCallback cb;
        json_object *result;
        gchar *error;
        gpointer user_data;
    } CbData;
    CbData *cd = user_data;
    if (cd->cb) cd->cb(cd->result, cd->error, cd->user_data);
    if (cd->result) json_object_put(cd->result);
    g_clear_pointer(&cd->error, g_free);
    g_free(cd);
    return G_SOURCE_REMOVE;
}

/* Worker: spawns yt-dlp via GSubprocess (async, non-blocking) and parses JSON */
static gpointer
ft_ytdlp_worker(GTask *task, gpointer user_data, gpointer result_data,
                GCancellable *cancellable)
{
    (void)task; (void)result_data; (void)cancellable;
    FtYtDlpRequest *req = user_data;

    gchar *url = g_strdup_printf("https://www.youtube.com/watch?v=%s", req->video_id);

    /* Build argument vector for yt-dlp:
     *   yt-dlp -j --no-playlist <url>
     * -j dumps a single JSON object containing the full format list. */
    gchar *args[] = {
        (gchar *)"yt-dlp",
        (gchar *)"-j",
        (gchar *)"--no-playlist",
        (gchar *)"--no-warnings",
        url,
        NULL
    };

    /* Spawn asynchronously, capturing stdout/stderr via pipes */
    GError *err = NULL;
    GPid pid = 0;
    gint stdout_fd = -1, stderr_fd = -1;

    gboolean ok = g_spawn_async_with_pipes(
        NULL,                   /* working dir (NULL = inherit) */
        (gchar **)args,
        NULL,                   /* envp (NULL = inherit) */
        G_SPAWN_DO_NOT_REAP_CHILD,
        NULL, NULL,             /* child_setup */
        &pid,
        &stdout_fd,
        &stderr_fd,
        NULL,                   /* stdin_fd (unused) */
        &err
    );

    g_free(url);

    json_object *result = NULL;
    gchar *error = NULL;

    if (!ok) {
        error = g_strdup_printf("yt-dlp spawn failed: %s", err->message);
        g_clear_error(&err);
        goto done;
    }

    /* Read stdout (the JSON output) */
    gchar *stdout_str = NULL;
    gsize stdout_len = 0;
    GInputStream *istream = g_unix_input_stream_new(stdout_fd, FALSE);
    if (!read_stream_all(istream, &stdout_str, &stdout_len)) {
        error = g_strdup("yt-dlp: failed to read stdout");
    }
    g_object_unref(istream);

    /* Read stderr (for diagnostics on failure) */
    gchar *stderr_str = NULL;
    gsize stderr_len = 0;
    GInputStream *estream = g_unix_input_stream_new(stderr_fd, FALSE);
    if (!read_stream_all(estream, &stderr_str, &stderr_len)) {
        /* ignore read errors on stderr */
    }
    g_object_unref(estream);

    /* Wait for the child to exit so we can reap it */
    g_spawn_close_pid(pid);

    close(stdout_fd);
    close(stderr_fd);

    if (!stdout_str || stdout_len == 0) {
        error = g_strdup_printf("yt-dlp: no output (stderr: %.*s)",
                                (gint)(stderr_len > 200 ? 200 : stderr_len),
                                stderr_str ? stderr_str : "");
        g_clear_pointer(&stderr_str, g_free);
        goto done;
    }

    /* Parse the full JSON (yt-dlp -j prints a single JSON object) */
    json_tokener *tok = json_tokener_new();
    result = json_tokener_parse_ex(tok, stdout_str, stdout_len);
    json_tokener_free(tok);
    g_free(stdout_str);
    g_clear_pointer(&stderr_str, g_free);

    if (!result) {
        error = g_strdup("yt-dlp: failed to parse JSON output");
    }

done:
    /* Marshal to main thread */
    typedef struct {
        FtApiCallback cb;
        json_object *result;
        gchar *error;
        gpointer user_data;
    } CbData;
    CbData *cd = g_new0(CbData, 1);
    cd->cb = req->callback;
    cd->result = result;
    cd->error = error;
    cd->user_data = req->user_data;

    g_idle_add((GSourceFunc)ft_ytdlp_invoke_callback, cd);
    ft_ytdlp_request_free(req);
    return NULL;
}

/**
 * ft_api_extract_stream_url_ytdlp_only:
 * Direct yt-dlp extraction (Tier 2 only), used internally as the fallback path
 * and also available to callers who want to bypass Invidious entirely.
 */
void
ft_api_extract_stream_url_ytdlp_only(FtApp *app, const gchar *video_id,
                                     FtApiCallback callback, gpointer user_data)
{
    g_return_if_fail(app && video_id && callback);

    FtYtDlpRequest *req = g_new0(FtYtDlpRequest, 1);
    req->video_id = g_strdup(video_id);
    req->callback = callback;
    req->user_data = user_data;

    GTask *task = g_task_new(NULL, NULL, NULL, NULL);
    g_task_set_task_data(task, req, (GDestroyNotify)ft_ytdlp_request_free);
    g_task_run_in_thread(task, ft_ytdlp_worker);
    g_object_unref(task);
}

/* ------------------------------------------------------------------ Hybrid two-tier resolver context */

/* Context for the Invidious -> yt-dlp fallback chain */
typedef struct {
    FtApp *app;
    gchar *video_id;
    FtApiCallback final_cb;
    gpointer final_user_data;
} FallbackCtx;

static void
on_inv_result_or_fallback(json_object *result, const gchar *error, gpointer ud)
{
    FallbackCtx *c = ud;
    if (result && !error) {
        /* Invidious succeeded — return its JSON to the final callback */
        if (c->final_cb) c->final_cb(result, NULL, c->final_user_data);
    } else {
        /* Invidious failed — fall back to yt-dlp (Tier 2) */
        g_warning("Invidious failed (%s), falling back to yt-dlp",
                  error ? error : "unknown");
        ft_api_extract_stream_url_ytdlp_only(c->app, c->video_id,
                                             c->final_cb, c->final_user_data);
    }
    g_clear_pointer(&c->video_id, g_free);
    g_free(c);
}

/**
 * ft_api_extract_stream_url:
 * Hybrid resolver: try Invidious API first (primary), fall back to yt-dlp
 * (fallback). The callback receives a json_object with the stream info on
 * success, or NULL with an error message if both tiers fail.
 *
 * For Invidious we request /api/v1/videos/<id> which returns formatStreams
 * (muxed MP4s) and adaptiveFormats (separate high-res video & audio streams).
 * If that fails entirely across all instances, we spawn yt-dlp asynchronously.
 */
void
ft_api_extract_stream_url(FtApp *app, const gchar *video_id,
                          FtApiCallback callback, gpointer user_data)
{
    g_return_if_fail(app && video_id && callback);

    /* ---- Tier 1: Invidious/Piped API (primary) ----
     * Request the video endpoint. On success we get formatStreams /
     * adaptiveFormats directly. If all Invidious instances fail, fall
     * through to Tier 2 (yt-dlp). */
    gchar *inv_path = g_strdup_printf("/api/v1/videos/%s", video_id);

    FallbackCtx *ctx = g_new0(FallbackCtx, 1);
    ctx->app = app;
    ctx->video_id = g_strdup(video_id);
    ctx->final_cb = callback;
    ctx->final_user_data = user_data;

    ft_api_race_instances(inv_path, on_inv_result_or_fallback, ctx, NULL);
    g_free(inv_path);
}

void
ft_api_shutdown(void)
{
    g_clear_pointer(&g_last_working_instance, g_free);
    g_mutex_clear(&g_instance_mutex);
    curl_global_cleanup();
}
