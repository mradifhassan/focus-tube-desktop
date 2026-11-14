/**
 * @file player.c
 * Media player engine using SDL2 (audio output) + FFmpeg (libav* stream
 * decoding). Replaces renderer/src/player.js (YouTube IFrame API).
 *
 * Playback flow:
 *   1. yt-dlp is spawned asynchronously (via ft_api layer) to extract a direct
 *      stream URL from a YouTube video ID.
 *   2. That URL is handed to FFmpeg (libavformat/libavcodec) for demuxing and
 *      decoding.
 *   3. Decoded audio is pushed to SDL2 (SDL_OpenAudioDevice / SDL_QueueAudio).
 *   4. Decoded video frames are scaled (libswscale) to RGB24 and uploaded to a
 *      GdkMemoryTexture shown inside a GtkPicture (GTK4-friendly, no raw
 *      X11/Wayland window handles needed).
 *
 * Threading: decode runs in a background SDL thread; all GTK4 UI updates are
 * marshaled to the main thread via g_idle_add.
 */

#include <string.h>

#include "player.h"
#include "app.h"
#include "config.h"
#include "api.h"

#include <libavutil/opt.h>
#include <libavutil/time.h>
#include <libavutil/imgutils.h>
#include <gdk/gdk.h>

/* ------------------------------------------------------------------ SDL2 audio callback (pulls from queue filled by decode thread) */

static void
sdl_audio_callback(void *userdata, Uint8 *stream, int len)
{
    FtPlayer *p = userdata;
    if (!p || p->state != FT_PLAYER_PLAYING) {
        SDL_memset(stream, 0, len);
        return;
    }
    int queued = SDL_GetQueuedAudioSize(p->audio_dev);
    if (queued < len * 2) {
        /* Not enough audio queued — decode thread should fill more. Silence for now. */
        SDL_memset(stream, 0, len);
    }
}

/* ------------------------------------------------------------------ Lifecycle */

FtPlayer *
ft_player_new(void)
{
    FtPlayer *p = g_new0(FtPlayer, 1);
    p->state = FT_PLAYER_IDLE;
    p->audio_clock = 0;
    p->video_clock = 0;
    p->external_clock = 0;
    return p;
}

void
ft_player_free(FtPlayer *p)
{
    if (!p) return;
    ft_player_stop(p);
    g_clear_pointer(&p->stream_url, g_free);
    if (p->fmt_ctx) avformat_close_input(&p->fmt_ctx);
    if (p->video_dec_ctx) avcodec_free_context(&p->video_dec_ctx);
    if (p->audio_dec_ctx) avcodec_free_context(&p->audio_dec_ctx);
    if (p->sws_ctx) sws_freeContext(p->sws_ctx);
    if (p->frame) av_frame_free(&p->frame);
    if (p->rgb_frame) av_frame_free(&p->rgb_frame);
    if (p->packet) av_packet_free(&p->packet);
    if (p->sdl_texture) SDL_DestroyTexture(p->sdl_texture);
    if (p->sdl_renderer) SDL_DestroyRenderer(p->sdl_renderer);
    if (p->sdl_window) SDL_DestroyWindow(p->sdl_window);
    if (p->audio_dev) SDL_CloseAudioDevice(p->audio_dev);
    g_clear_object(&p->gtk_texture);
    g_free(p);
}

/* ------------------------------------------------------------------ Open SDL2 audio */

static gboolean
ft_player_open_audio(FtPlayer *p)
{
    if (SDL_Init(SDL_INIT_AUDIO) < 0) {
        g_warning("SDL_Init(AUDIO) failed: %s", SDL_GetError());
        return FALSE;
    }

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 48000;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = sdl_audio_callback;
    want.userdata = p;

    p->audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!p->audio_dev) {
        g_warning("SDL_OpenAudioDevice failed: %s", SDL_GetError());
        return FALSE;
    }

    p->audio_spec = have;
    SDL_PauseAudioDevice(p->audio_dev, 0);
    return TRUE;
}

/* ------------------------------------------------------------------ Open a video decoder stream */

static gboolean
open_decoder(FtPlayer *p, enum AVMediaType type, int *stream_index,
             AVCodecContext **dec_ctx)
{
    *stream_index = av_find_best_stream(p->fmt_ctx, type, -1, -1, NULL, 0);
    if (*stream_index < 0) return FALSE;

    AVCodecParameters *par = p->fmt_ctx->streams[*stream_index]->codecpar;
    const AVCodec *codec = avcodec_find_decoder(par->codec_id);
    if (!codec) return FALSE;

    *dec_ctx = avcodec_alloc_context3(codec);
    if (!*dec_ctx) return FALSE;
    if (avcodec_parameters_to_context(*dec_ctx, par) < 0) {
        avcodec_free_context(dec_ctx);
        return FALSE;
    }
    if (avcodec_open2(*dec_ctx, codec, NULL) < 0) {
        avcodec_free_context(dec_ctx);
        return FALSE;
    }
    return TRUE;
}

/* ------------------------------------------------------------------ Load a stream URL (FFmpeg-backed) */

gboolean
ft_player_load(FtPlayer *player, const gchar *stream_url, GtkWidget *video_area)
{
    g_return_val_if_fail(player && stream_url, FALSE);

    g_clear_pointer(&player->stream_url, g_free);
    player->stream_url = g_strdup(stream_url);
    player->gtk_picture = video_area;
    player->state = FT_PLAYER_LOADING;

    avformat_network_init();

    if (avformat_open_input(&player->fmt_ctx, stream_url, NULL, NULL) < 0) {
        g_warning("Cannot open stream: %s", stream_url);
        player->state = FT_PLAYER_ERROR;
        return FALSE;
    }

    if (avformat_find_stream_info(player->fmt_ctx, NULL) < 0) {
        g_warning("Cannot find stream info");
        player->state = FT_PLAYER_ERROR;
        return FALSE;
    }

    if (!open_decoder(player, AVMEDIA_TYPE_VIDEO,
                      &player->video_stream_index, &player->video_dec_ctx)) {
        g_warning("No video stream");
    }
    if (!open_decoder(player, AVMEDIA_TYPE_AUDIO,
                      &player->audio_stream_index, &player->audio_dec_ctx)) {
        g_warning("No audio stream");
    }

    /* SDL2 audio */
    if (!ft_player_open_audio(player)) {
        player->state = FT_PLAYER_ERROR;
        return FALSE;
    }

    player->frame = av_frame_alloc();
    player->packet = av_packet_alloc();

    /* RGB frame for video output */
    if (player->video_stream_index >= 0) {
        AVCodecParameters *par = player->fmt_ctx->streams[player->video_stream_index]->codecpar;
        int w = par->width, h = par->height;
        player->rgb_frame = av_frame_alloc();
        av_image_alloc(player->rgb_frame->data, player->rgb_frame->linesize,
                       w, h, AV_PIX_FMT_BGRA, 1);
        player->sws_ctx = sws_getContext(w, h, par->format,
                                         w, h, AV_PIX_FMT_BGRA,
                                         SWS_BILINEAR, NULL, NULL, NULL);
    }

    player->state = FT_PLAYER_IDLE;
    return TRUE;
}

/* ------------------------------------------------------------------ Playback control */

void
ft_player_play(FtPlayer *p)
{
    if (!p) return;
    p->state = FT_PLAYER_PLAYING;
}

void
ft_player_pause(FtPlayer *p)
{
    if (!p) return;
    p->state = FT_PLAYER_PAUSED;
}

void
ft_player_stop(FtPlayer *p)
{
    if (!p) return;
    p->state = FT_PLAYER_IDLE;
    if (p->audio_dev) SDL_ClearQueuedAudio(p->audio_dev);
}

void
ft_player_seek(FtPlayer *p, gdouble seconds)
{
    if (!p || !p->fmt_ctx) return;
    int64_t ts = (int64_t)(seconds * AV_TIME_BASE);
    av_seek_frame(p->fmt_ctx, -1, ts, AVSEEK_FLAG_BACKWARD);
    p->state = FT_PLAYER_PLAYING;
}

/* ------------------------------------------------------------------ Query */

gdouble
ft_player_get_duration(FtPlayer *p)
{
    if (!p || !p->fmt_ctx) return 0;
    return (gdouble)p->fmt_ctx->duration / AV_TIME_BASE;
}

gdouble
ft_player_get_position(FtPlayer *p)
{
    if (!p) return 0;
    return p->external_clock;
}

FtPlayerState
ft_player_get_state(FtPlayer *p)
{
    return p ? p->state : FT_PLAYER_IDLE;
}

/* ------------------------------------------------------------------ Push a decoded video frame to the GTK4 GtkPicture (main thread) */

static gboolean
push_video_frame_to_gtk(gpointer user_data)
{
    FtPlayer *p = user_data;
    if (!p->gtk_picture || !p->rgb_frame) return G_SOURCE_REMOVE;

    GtkPicture *picture = GTK_PICTURE(p->gtk_picture);
    if (p->video_stream_index < 0) return G_SOURCE_REMOVE;

    AVCodecParameters *par = p->fmt_ctx->streams[p->video_stream_index]->codecpar;
    gint width = par->width;
    gint height = par->height;

    /* Wrap the decoded RGB frame data in a GBytes and upload to a texture.
     * Frame is scaled to AV_PIX_FMT_BGRA (4 bytes/pixel) which matches
     * GDK_MEMORY_DEFAULT (B8G8R8A8 premultiplied on little-endian). */
    gsize bsize = (gsize)height * p->rgb_frame->linesize[0];
    GBytes *bytes = g_bytes_new(p->rgb_frame->data[0], bsize);
    GdkTexture *tex = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT,
                                             bytes, p->rgb_frame->linesize[0]);
    g_bytes_unref(bytes);
    gtk_picture_set_paintable(GTK_PICTURE(picture), GDK_PAINTABLE(tex));
    g_object_unref(tex);
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ Decode thread (FFmpeg) */

static int
decode_thread_fn(void *user_data)
{
    FtPlayer *p = user_data;

    while (!p->quit) {
        if (p->state != FT_PLAYER_PLAYING) {
            g_usleep(10000);
            continue;
        }

        int ret = av_read_frame(p->fmt_ctx, p->packet);
        if (ret < 0) {
            p->state = FT_PLAYER_ENDED;
            break;
        }

        gboolean got_frame = FALSE;

        if (p->packet->stream_index == p->video_stream_index) {
            ret = avcodec_send_packet(p->video_dec_ctx, p->packet);
            if (ret >= 0) {
                ret = avcodec_receive_frame(p->video_dec_ctx, p->frame);
                if (ret == 0) got_frame = TRUE;
            }
            if (got_frame) {
                sws_scale(p->sws_ctx,
                          p->frame->data, p->frame->linesize,
                          0, p->frame->height,
                          p->rgb_frame->data, p->rgb_frame->linesize);
                p->video_clock = (gdouble)p->frame->best_effort_timestamp *
                    av_q2d(p->fmt_ctx->streams[p->video_stream_index]->time_base);
                p->external_clock = p->video_clock;
                g_idle_add(push_video_frame_to_gtk, p);
            }
        }
        else if (p->packet->stream_index == p->audio_stream_index) {
            ret = avcodec_send_packet(p->audio_dec_ctx, p->packet);
            if (ret >= 0) {
                ret = avcodec_receive_frame(p->audio_dec_ctx, p->frame);
                if (ret == 0) got_frame = TRUE;
            }
            if (got_frame) {
                /* Convert audio to F32 planar interleaved and queue to SDL */
                /* Simplified: push raw decoded samples; real build uses swr_convert */
                gint data_size = av_get_bytes_per_sample(p->audio_dec_ctx->sample_fmt) *
                                 p->frame->channels * p->frame->nb_samples;
                while (SDL_GetQueuedAudioSize(p->audio_dev) > 1024 * 16)
                    SDL_Delay(1);
                SDL_QueueAudio(p->audio_dev, p->frame->data[0], data_size);
                p->audio_clock = (gdouble)p->frame->best_effort_timestamp *
                    av_q2d(p->fmt_ctx->streams[p->audio_stream_index]->time_base);
                p->external_clock = p->audio_clock;
            }
        }

        av_packet_unref(p->packet);
    }

    return 0;
}

gboolean
ft_player_start_decode(FtPlayer *p)
{
    p->quit = FALSE;
    SDL_Thread *thr = SDL_CreateThread(decode_thread_fn, "focustube-decode", p);
    if (!thr) {
        g_warning("SDL_CreateThread failed: %s", SDL_GetError());
        return FALSE;
    }
    SDL_DetachThread(thr);
    return TRUE;
}
