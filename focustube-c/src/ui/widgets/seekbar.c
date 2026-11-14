/**
 * @file ui/widgets/seekbar.c
 * Custom Cairo/Pango interactive timeline scrubber.
 *
 * Renders buffered range, played range, playhead, and hover timestamp preview
 * via Pango. Supports click/drag seeking. Emits "seek-requested" (seconds).
 *
 * Replaces a standard HTML5 <input type=range> seek bar.
 */

#include <string.h>
#include <math.h>

#include "ui/widgets/seekbar.h"

struct _FtSeekbar {
    GtkDrawingArea parent_instance;

    gdouble duration;   /* seconds */
    gdouble position;   /* seconds */
    gdouble buffered;   /* seconds (0..duration) */

    gboolean hovering;
    gdouble hover_x;    /* 0..1 fraction */
};

G_DEFINE_TYPE(FtSeekbar, ft_seekbar, GTK_TYPE_DRAWING_AREA)

enum {
    SEEK_REQUESTED,
    LAST_SIGNAL
};

static guint seekbar_signals[LAST_SIGNAL] = { 0 };

/* ------------------------------------------------------------------ Measure */

static void
ft_seekbar_measure(GtkWidget *widget, GtkOrientation orientation,
                   gint for_size, gint *minimum, gint *natural,
                   gint *minimum_baseline, gint *natural_baseline)
{
    (void)for_size; (void)minimum_baseline; (void)natural_baseline;
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        *minimum = 200;
        *natural = 400;
    } else {
        *minimum = 20;
        *natural = 20;
    }
}

/* ------------------------------------------------------------------ Draw */

static void
draw_bar_segment(cairo_t *cr, gdouble x, gdouble y, gdouble w, gdouble h,
                 const gdouble *rgba)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void
ft_seekbar_draw(GtkDrawingArea *area, cairo_t *cr, gint width, gint height,
                gpointer user_data)
{
    FtSeekbar *bar = FT_SEEKBAR(user_data);

    gdouble bar_y = height / 2 - 4;
    gdouble bar_h = 8;
    gdouble pad = 6;

    /* Background track */
    const gdouble track_rgba[] = { 0.25, 0.25, 0.25, 1.0 };
    draw_bar_segment(cr, pad, bar_y, width - 2 * pad, bar_h, track_rgba);

    if (bar->duration <= 0) {
        /* nothing more */
        return FALSE;
    }

    gdouble usable = width - 2 * pad;

    /* Buffered range */
    if (bar->buffered > 0) {
        gdouble bw = usable * (bar->buffered / bar->duration);
        const gdouble buf_rgba[] = { 0.45, 0.45, 0.45, 1.0 };
        draw_bar_segment(cr, pad, bar_y, bw, bar_h, buf_rgba);
    }

    /* Played range */
    if (bar->position > 0) {
        gdouble pw = usable * (bar->position / bar->duration);
        const gdouble play_rgba[] = { 0.24, 0.66, 0.95, 1.0 }; /* #3ea6ff */
        draw_bar_segment(cr, pad, bar_y, pw, bar_h, play_rgba);
    }

    /* Playhead */
    gdouble playhead_x = pad + usable * (bar->position / bar->duration);
    cairo_save(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_arc(cr, playhead_x, bar_y + bar_h / 2, 5, 0, 2 * G_PI);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.24, 0.66, 0.95);
    cairo_set_line_width(cr, 2);
    cairo_arc(cr, playhead_x, bar_y + bar_h / 2, 5, 0, 2 * G_PI);
    cairo_stroke(cr);
    cairo_restore(cr);

    /* Hover timestamp preview */
    if (bar->hovering && bar->position >= 0) {
        gdouble hx = pad + usable * bar->hover_x;
        gdouble secs = bar->hover_x * bar->duration;
        gint m = (gint)(secs / 60);
        gint s = (gint)secs % 60;
        gchar label[16];
        g_snprintf(label, sizeof(label), "%d:%02d", m, s);

        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                               CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 10);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, label, &ext);

        gdouble lx = hx - ext.width / 2;
        if (lx < pad) lx = pad;
        if (lx + ext.width > width - pad) lx = width - pad - ext.width;
        gdouble ly = bar_y - 20;

        cairo_save(cr);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.75);
        cairo_rectangle(cr, lx - 4, ly - 4, ext.width + 8, ext.height + 8);
        cairo_fill(cr);
        cairo_restore(cr);

        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_move_to(cr, lx, ly + ext.height);
        cairo_show_text(cr, label);
    }

    return FALSE;
}

/* ------------------------------------------------------------------ Input: click / drag / hover */

static gdouble
x_to_fraction(FtSeekbar *bar, gint width, gdouble x)
{
    gdouble pad = 6;
    gdouble usable = width - 2 * pad;
    if (usable <= 0) return 0;
    gdouble f = (x - pad) / usable;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    return f;
}

static void
do_seek(FtSeekbar *bar, gdouble fraction)
{
    gdouble secs = fraction * bar->duration;
    g_signal_emit(bar, seekbar_signals[SEEK_REQUESTED], 0, secs);
}

static gboolean
ft_seekbar_press(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y,
                 gpointer user_data)
{
    FtSeekbar *bar = FT_SEEKBAR(user_data);
    GtkWidget *widget = GTK_WIDGET(bar);
    gint width = gtk_widget_get_allocated_width(widget);
    do_seek(bar, x_to_fraction(bar, width, x));
    return TRUE;
}

static gboolean
ft_seekbar_drag_update(GtkEventControllerMotion *controller, gdouble x,
                       gdouble y, gpointer user_data)
{
    FtSeekbar *bar = FT_SEEKBAR(user_data);
    GtkWidget *widget = GTK_WIDGET(bar);
    gint width = gtk_widget_get_allocated_width(widget);
    bar->hover_x = x_to_fraction(bar, width, x);
    bar->hovering = TRUE;
    gtk_widget_queue_draw(GTK_WIDGET(bar));
    return TRUE;
}

static gboolean
ft_seekbar_drag_end(GtkEventControllerMotion *controller, gdouble x,
                    gdouble y, gpointer user_data)
{
    FtSeekbar *bar = FT_SEEKBAR(user_data);
    GtkWidget *widget = GTK_WIDGET(bar);
    gint width = gtk_widget_get_allocated_width(widget);
    do_seek(bar, x_to_fraction(bar, width, x));
    bar->hovering = FALSE;
    gtk_widget_queue_draw(GTK_WIDGET(bar));
    return TRUE;
}

/* ------------------------------------------------------------------ Public API */

GtkWidget *
ft_seekbar_new(void)
{
    FtSeekbar *bar = g_object_new(FT_TYPE_SEEKBAR, NULL);
    gtk_widget_set_hexpand(GTK_WIDGET(bar), TRUE);
    gtk_widget_set_size_request(GTK_WIDGET(bar), -1, 40);

    GtkGesture *click = gtk_gesture_click_new();
    gtk_widget_add_controller(GTK_WIDGET(bar), GTK_EVENT_CONTROLLER(click));
    g_signal_connect(click, "pressed", G_CALLBACK(ft_seekbar_press), bar);

    GtkEventController *motion = gtk_event_controller_motion_new();
    gtk_widget_add_controller(GTK_WIDGET(bar), motion);
    g_signal_connect(motion, "enter", G_CALLBACK(ft_seekbar_drag_update), bar);
    g_signal_connect(motion, "motion", G_CALLBACK(ft_seekbar_drag_update), bar);
    g_signal_connect(motion, "leave", G_CALLBACK(ft_seekbar_drag_end), bar);

    return GTK_WIDGET(bar);
}

void
ft_seekbar_set_duration(FtSeekbar *bar, gdouble duration)
{
    g_return_if_fail(FT_IS_SEEKBAR(bar));
    bar->duration = duration;
    gtk_widget_queue_draw(GTK_WIDGET(bar));
}

void
ft_seekbar_set_position(FtSeekbar *bar, gdouble position)
{
    g_return_if_fail(FT_IS_SEEKBAR(bar));
    bar->position = position;
    gtk_widget_queue_draw(GTK_WIDGET(bar));
}

void
ft_seekbar_set_buffered(FtSeekbar *bar, gdouble buffered)
{
    g_return_if_fail(FT_IS_SEEKBAR(bar));
    bar->buffered = buffered;
    gtk_widget_queue_draw(GTK_WIDGET(bar));
}

gdouble
ft_seekbar_get_duration(FtSeekbar *bar)
{
    g_return_val_if_fail(FT_IS_SEEKBAR(bar), 0);
    return bar->duration;
}

gdouble
ft_seekbar_get_position(FtSeekbar *bar)
{
    g_return_val_if_fail(FT_IS_SEEKBAR(bar), 0);
    return bar->position;
}

/* ------------------------------------------------------------------ Boilerplate */

static void
ft_seekbar_class_init(FtSeekbarClass *klass)
{
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(klass),
                                   ft_seekbar_draw, NULL, NULL);

    seekbar_signals[SEEK_REQUESTED] = g_signal_new(
        FT_SEEKBAR_SIGNAL_SEEK_REQUESTED, G_TYPE_FROM_CLASS(klass),
        G_SIGNAL_RUN_LAST, 0, NULL, NULL, g_cclosure_marshal_generic,
        G_TYPE_NONE, 1, G_TYPE_DOUBLE);
}

static void
ft_seekbar_init(FtSeekbar *bar)
{
    gtk_widget_set_can_focus(GTK_WIDGET(bar), TRUE);
}
