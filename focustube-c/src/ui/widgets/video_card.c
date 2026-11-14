/**
 * @file ui/widgets/video_card.c
 * Custom Cairo/Pango video card widget.
 *
 * Renders a thumbnail (GdkTexture) with rounded corners via Cairo, a duration
 * badge, a channel avatar circle with initials, and Pango-formatted title +
 * channel name text (wrapped/ellipsized).
 *
 * Emits "video-activated" with the video id when clicked.
 *
 * Replaces the HTML/CSS videoCardHtml() in renderer/src/app.js.
 */

#include <string.h>
#include <math.h>

#include "ui/widgets/video_card.h"
#include "config.h"

struct _FtVideoCard {
    GtkDrawingArea parent_instance;

    FtVideo *video;             /* borrowed */
    GdkPixbuf *thumb_pixbuf;    /* owned */
    gint thumb_width, thumb_height;

    gboolean hovered;
    gboolean active;
};

G_DEFINE_TYPE(FtVideoCard, ft_video_card, GTK_TYPE_DRAWING_AREA)

enum {
    VIDEO_ACTIVATED,
    LAST_SIGNAL
};

static guint video_card_signals[LAST_SIGNAL] = { 0 };

/* ------------------------------------------------------------------ Thumbnail loading (async, main-thread idle) */

typedef struct {
    FtVideoCard *card;
    gchar *url;
} ThumbLoadData;

static gboolean
thumb_load_idle(gpointer user_data)
{
    ThumbLoadData *d = user_data;
    FtVideoCard *card = d->card;

    /* Load thumbnail from URL into a GdkTexture (via GdkPixbuf). In a real
     * build this would be async via libcurl; here we attempt direct load. */
    GdkPixbuf *pixbuf = gdk_pixbuf_new_from_file(d->url, NULL);
    if (!pixbuf) {
        /* fallback: solid color */
        pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 64, 64);
        gdk_pixbuf_fill(pixbuf, 0x222222ff);
    }

    g_clear_object(&card->thumb_pixbuf);
    card->thumb_pixbuf = pixbuf;

    card->thumb_width = gdk_pixbuf_get_width(pixbuf);
    card->thumb_height = gdk_pixbuf_get_height(pixbuf);

    gtk_widget_queue_draw(GTK_WIDGET(card));
    g_clear_pointer(&d->url, g_free);
    g_free(d);
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ Measure / layout */

static void
ft_video_card_measure(GtkWidget *widget, GtkOrientation orientation,
                      gint for_size, gint *minimum, gint *natural,
                      gint *minimum_baseline, gint *natural_baseline)
{
    (void)for_size; (void)minimum_baseline; (void)natural_baseline;

    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        *minimum = 220;
        *natural = 280;
    } else {
        *minimum = 140;   /* thumbnail aspect */
        *natural = 240;
    }
}

/* ------------------------------------------------------------------ Draw */

static cairo_surface_t *
render_rounded_thumbnail(FtVideoCard *card, cairo_t *cr,
                         gdouble x, gdouble y, gdouble w, gdouble h)
{
    gdouble radius = 10;

    /* Clip to rounded rect */
    cairo_save(cr);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - radius, y + radius, radius, -G_PI / 2, 0);
    cairo_arc(cr, x + w - radius, y + h - radius, radius, 0, G_PI / 2);
    cairo_arc(cr, x + radius, y + h - radius, radius, G_PI / 2, G_PI);
    cairo_arc(cr, x + radius, y + radius, radius, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
    cairo_clip(cr);

    if (card->thumb_pixbuf) {
        gint tw = gdk_pixbuf_get_width(card->thumb_pixbuf);
        gint th = gdk_pixbuf_get_height(card->thumb_pixbuf);
        /* Paint pixbuf scaled to fill */
        gdk_cairo_set_source_pixbuf(cr, card->thumb_pixbuf, x, y);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
        /* scale to cover */
        cairo_matrix_t m;
        cairo_matrix_init_scale(&m, w / (gdouble)tw, h / (gdouble)th);
        cairo_pattern_set_matrix(cairo_get_source(cr), &m);
        cairo_paint(cr);
    } else {
        cairo_set_source_rgb(cr, 0.13, 0.13, 0.13);
        cairo_paint(cr);
    }

    cairo_restore(cr);

    /* Border stroke */
    cairo_set_source_rgba(cr, 0.15, 0.15, 0.15, 0.6);
    cairo_set_line_width(cr, 1);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - radius, y + radius, radius, -G_PI / 2, 0);
    cairo_arc(cr, x + w - radius, y + h - radius, radius, 0, G_PI / 2);
    cairo_arc(cr, x + radius, y + h - radius, radius, G_PI / 2, G_PI);
    cairo_arc(cr, x + radius, y + radius, radius, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
    cairo_stroke(cr);

    return NULL;
}

static void
draw_duration_badge(cairo_t *cr, gdouble x, gdouble y, gdouble w, gdouble h,
                    const gchar *text)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.75);
    cairo_arc(cr, x + w - 4, y + h - 4, 3, 0, 2 * G_PI);
    cairo_fill(cr);

    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9);

    cairo_text_extents_t ext;
    cairo_text_extents(cr, text, &ext);
    cairo_move_to(cr, x + w - 4 - ext.width, y + h - 4 + ext.height / 2);
    cairo_show_text(cr, text);
    cairo_restore(cr);
}

static PangoLayout *
create_title_layout(cairo_t *cr, const gchar *text, gdouble width)
{
    PangoLayout *layout = pango_cairo_create_layout(cr);
    pango_layout_set_width(layout, (gint)(width * PANGO_SCALE));
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_text(layout, text, -1);

    PangoFontDescription *desc = pango_font_description_from_string("Sans Bold 10");
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);

    return layout;
}

static PangoLayout *
create_channel_layout(cairo_t *cr, const gchar *text, gdouble width)
{
    PangoLayout *layout = pango_cairo_create_layout(cr);
    pango_layout_set_width(layout, (gint)(width * PANGO_SCALE));
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_text(layout, text, -1);

    PangoFontDescription *desc = pango_font_description_from_string("Sans 9");
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);

    return layout;
}

static void
ft_video_card_draw(GtkDrawingArea *area, cairo_t *cr, gint width, gint height,
                   gpointer user_data)
{
    FtVideoCard *card = FT_VIDEO_CARD(user_data);
    FtVideo *v = card->video;

    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_paint(cr); /* card background */

    gdouble pad = 6;
    gdouble thumb_w = width - 2 * pad;
    gdouble thumb_h = thumb_w * 9.0 / 16.0; /* 16:9 aspect */

    /* 1. Thumbnail with rounded corners */
    render_rounded_thumbnail(card, cr, pad, pad, thumb_w, thumb_h);

    /* 2. Duration badge */
    if (v && v->duration)
        draw_duration_badge(cr, pad, pad, thumb_w, thumb_h, v->duration);

    /* 3. Channel avatar circle */
    gdouble av_r = 18;
    gdouble av_x = pad + 4;
    gdouble av_y = pad + thumb_h + 8;

    cairo_save(cr);
    cairo_arc(cr, av_x + av_r, av_y + av_r, av_r, 0, 2 * G_PI);
    cairo_clip(cr);
    cairo_set_source_rgb(cr, 0.3, 0.7, 0.5); /* emerald-ish default */
    cairo_fill(cr);
    cairo_restore(cr);

    /* avatar initials */
    if (v && v->initials) {
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                               CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 11);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, v->initials, &ext);
        cairo_move_to(cr, av_x + av_r - ext.width / 2 + ext.x_bearing,
                      av_y + av_r + ext.height / 2 - ext.y_bearing);
        cairo_show_text(cr, v->initials);
    }

    /* 4. Title + channel text (Pango) */
    gdouble text_x = av_x + 2 * av_r + 8;
    gdouble text_w = width - text_x - pad;

    if (v && v->title) {
        PangoLayout *layout = create_title_layout(cr, v->title, text_w);
        gint t_w, t_h;
        pango_layout_get_size(layout, &t_w, &t_h);
        cairo_move_to(cr, text_x, pad + thumb_h + 10);
        pango_cairo_show_layout(cr, layout);
        g_object_unref(layout);
    }

    if (v && v->channel_name) {
        PangoLayout *layout = create_channel_layout(cr, v->channel_name, text_w);
        cairo_set_source_rgba(cr, 0.7, 0.7, 0.7, 1);
        cairo_move_to(cr, text_x, pad + thumb_h + 10 + 30);
        pango_cairo_show_layout(cr, layout);
        g_object_unref(layout);
    }
}

/* ------------------------------------------------------------------ Click handling */

static gboolean
ft_video_card_click(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y,
                    gpointer user_data)
{
    FtVideoCard *card = FT_VIDEO_CARD(user_data);
    if (card->video && card->video->id)
        g_signal_emit(card, video_card_signals[VIDEO_ACTIVATED], 0,
                      card->video->id);
    return TRUE;
}

/* ------------------------------------------------------------------ Public API */

GtkWidget *
ft_video_card_new(FtVideo *video)
{
    FtVideoCard *card = g_object_new(FT_TYPE_VIDEO_CARD, NULL);
    card->video = video;

    /* Request size */
    gtk_widget_set_size_request(GTK_WIDGET(card), 220, 260);

    /* Gesture for click */
    GtkGesture *click = gtk_gesture_click_new();
    gtk_widget_add_controller(GTK_WIDGET(card), GTK_EVENT_CONTROLLER(click));
    g_signal_connect(click, "pressed", G_CALLBACK(ft_video_card_click), card);

    /* Load thumbnail asynchronously */
    if (video && video->thumbnail) {
        ThumbLoadData *d = g_new0(ThumbLoadData, 1);
        d->card = card;
        d->url = g_strdup(video->thumbnail);
        g_idle_add(thumb_load_idle, d);
    }

    return GTK_WIDGET(card);
}

void
ft_video_card_set_video(FtVideoCard *card, FtVideo *video)
{
    g_return_if_fail(FT_IS_VIDEO_CARD(card));
    card->video = video;
    gtk_widget_queue_draw(GTK_WIDGET(card));
}

FtVideo *
ft_video_card_get_video(FtVideoCard *card)
{
    g_return_val_if_fail(FT_IS_VIDEO_CARD(card), NULL);
    return card->video;
}

/* ------------------------------------------------------------------ Boilerplate */

static void
ft_video_card_class_init(FtVideoCardClass *klass)
{
    GtkWidgetClass *wclass = GTK_WIDGET_CLASS(klass);

    wclass->measure = ft_video_card_measure;
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(klass),
                                   ft_video_card_draw, NULL, NULL);

    video_card_signals[VIDEO_ACTIVATED] = g_signal_new(
        FT_VIDEO_CARD_SIGNAL_ACTIVATED, G_TYPE_FROM_CLASS(klass),
        G_SIGNAL_RUN_LAST, 0, NULL, NULL, g_cclosure_marshal_generic,
        G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
ft_video_card_init(FtVideoCard *card)
{
    gtk_widget_set_can_focus(GTK_WIDGET(card), TRUE);
    gtk_widget_set_cursor_from_name(GTK_WIDGET(card), "pointer");
}
