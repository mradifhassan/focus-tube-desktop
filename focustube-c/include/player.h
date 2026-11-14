#ifndef FOCUSTUBE_PLAYER_H
#define FOCUSTUBE_PLAYER_H

#include <glib.h>
#include <SDL2/SDL.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>

#include "app.h"

/* ------------------------------------------------------------------ Player state */
typedef enum {
    FT_PLAYER_IDLE,
    FT_PLAYER_LOADING,
    FT_PLAYER_PLAYING,
    FT_PLAYER_PAUSED,
    FT_PLAYER_SEEKING,
    FT_PLAYER_ENDED,
    FT_PLAYER_ERROR,
} FtPlayerState;

typedef struct _FtPlayer {
    FtPlayerState state;

    /* Stream URL (extracted via yt-dlp subprocess) */
    gchar *stream_url;

    /* SDL2 */
    SDL_Window *sdl_window;
    SDL_Renderer *sdl_renderer;
    SDL_Texture *sdl_texture;
    SDL_AudioDeviceID audio_dev;
    SDL_AudioSpec audio_spec;

    /* FFmpeg */
    AVFormatContext *fmt_ctx;
    int video_stream_index;
    int audio_stream_index;
    AVCodecContext *video_dec_ctx;
    AVCodecContext *audio_dec_ctx;
    struct SwsContext *sws_ctx;
    AVFrame *frame;
    AVFrame *rgb_frame;
    AVPacket *packet;

    /* A/V sync clock */
    gdouble audio_clock;
    gdouble video_clock;
    gdouble external_clock;

    /* Video output target (GTK4-friendly approach) */
    gpointer gtk_picture;         /* GtkPicture* when embedded in GTK4 */
    GdkTexture *gtk_texture;      /* GdkTexture* for the current frame */

    gboolean quit;
} FtPlayer;

/* ------------------------------------------------------------------ Lifecycle */
FtPlayer *ft_player_new(void);
void ft_player_free(FtPlayer *player);

/* Load a video by direct stream URL (from yt-dlp extraction). */
gboolean ft_player_load(FtPlayer *player, const gchar *stream_url,
                        GtkWidget *video_area);

/* Playback control */
void ft_player_play(FtPlayer *player);
void ft_player_pause(FtPlayer *player);
void ft_player_stop(FtPlayer *player);
void ft_player_seek(FtPlayer *player, gdouble seconds);

/* Query */
gdouble ft_player_get_duration(FtPlayer *player);
gdouble ft_player_get_position(FtPlayer *player);
FtPlayerState ft_player_get_state(FtPlayer *player);

/* ------------------------------------------------------------------ Decode thread (FFmpeg-backed when available) */
gpointer ft_player_decode_thread(gpointer user_data);
gboolean ft_player_start_decode(FtPlayer *player);

#endif /* FOCUSTUBE_PLAYER_H */
