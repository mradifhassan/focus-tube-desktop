/**
 * @file main.c
 * FocusTube pure C desktop app — entry point.
 * Replaces Electron main.js + renderer/src/main.js.
 *
 * Bootstraps a GtkApplication, opens a GtkApplicationWindow with a
 * GtkHeaderBar and GtkStack, and runs the GLib main loop.
 */

#include <gtk/gtk.h>

#include "app.h"

/* Global app pointer (declared in app.h) */
FtApp *g_app = NULL;

static gboolean
on_command_line(GApplication *app, GApplicationCommandLine *cmdline,
                gpointer user_data)
{
    (void)cmdline; (void)user_data;
    g_application_hold(app);
    g_application_activate(G_APPLICATION(app));
    g_application_release(app);
    return TRUE;
}

static void
on_activate(GtkApplication *app, gpointer user_data)
{
    (void)user_data;
    g_app = g_new0(FtApp, 1);
    g_app->app = app;

    ft_app_init(g_app);

    GtkWidget *window = gtk_application_window_new(app);
    g_app->window = GTK_APPLICATION_WINDOW(window);

    gtk_window_set_title(GTK_WINDOW(window), "FocusTube");
    gtk_window_set_default_size(GTK_WINDOW(window), WINDOW_DEFAULT_WIDTH,
                                WINDOW_DEFAULT_HEIGHT);
    gtk_window_set_resizable(GTK_WINDOW(window), TRUE);

    ft_app_render(g_app);

    gtk_window_present(GTK_WINDOW(window));
}

int
main(int argc, char **argv)
{
    g_autoptr(GtkApplication) app = NULL;

    app = gtk_application_new(FOCUSTUBE_APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "command-line", G_CALLBACK(on_command_line), NULL);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);

    int status = g_application_run(G_APPLICATION(app), argc, argv);
    return status;
}
