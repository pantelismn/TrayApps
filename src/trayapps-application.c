#include "config.h"

#include <glib/gi18n.h>

#include "trayapps-application.h"
#include "trayapps-window.h"
#include "trayapps-preferences-window.h"
#include "status-notifier-watcher.h"
#include "trayapps-autostart.h"

struct _TrayappsApplication
{
    AdwApplication parent_instance;

    GSettings *settings;
    TrayappsPreferencesWindow *preferences_dialog;
};

G_DEFINE_FINAL_TYPE (TrayappsApplication, trayapps_application, ADW_TYPE_APPLICATION)

TrayappsApplication *
trayapps_application_new (const char        *application_id,
                          GApplicationFlags  flags)
{
    g_return_val_if_fail (application_id != NULL, NULL);

    return g_object_new (TRAYAPPS_TYPE_APPLICATION,
                         "application-id", application_id,
                         "flags", flags,
                         "resource-base-path", "/io/github/pantelismn/TrayApps",
                         NULL);
}

static void trayapps_application_startup (GApplication *app);
static void trayapps_application_shutdown (GApplication *app);

static void
trayapps_application_activate (GApplication *app)
{
    GtkWindow *window = NULL;
    GList *windows;

    g_assert (TRAYAPPS_IS_APPLICATION (app));

    /* Look for an existing window, including a hidden one. */
    windows = gtk_application_get_windows (GTK_APPLICATION (app));

    for (GList *l = windows; l != NULL; l = l->next)
    {
        if (TRAYAPPS_IS_WINDOW (l->data))
        {
            window = GTK_WINDOW (l->data);
            break;
        }
    }

    /* Create a window only if one does not already exist. */
    if (window == NULL)
    {
        window = g_object_new (
            TRAYAPPS_TYPE_WINDOW,
            "application", app,
            NULL
        );
    }

    /* Present the existing or newly created window. */
    gtk_window_present (window);
}

static void
trayapps_application_class_init (TrayappsApplicationClass *klass)
{
    GApplicationClass *app_class = G_APPLICATION_CLASS (klass);

    app_class->startup = trayapps_application_startup;
    app_class->activate = trayapps_application_activate;
    app_class->shutdown = trayapps_application_shutdown;
}

static void
trayapps_application_about_action (GSimpleAction *action,
                                   GVariant      *parameter,
                                   gpointer       user_data)
{
    static const char *developers[] = {"Pantelis", NULL};
    TrayappsApplication *self = user_data;
    GtkWindow *window = NULL;

    g_assert (TRAYAPPS_IS_APPLICATION (self));

    window = gtk_application_get_active_window (GTK_APPLICATION (self));

    adw_show_about_dialog (window != NULL ? GTK_WIDGET (window) : NULL,
                           "application-name", "Tray Apps",
                           "application-icon", "io.github.pantelismn.TrayApps",
                           "developer-name", "Pantelis",
                           "translator-credits", _("translator-credits"),
                           "version", "0.2.0",
                           "developers", developers,
                           "copyright", "© 2026 Pantelis",
                           NULL);
}

static void
trayapps_application_quit_action (GSimpleAction *action,
                                  GVariant      *parameter,
                                  gpointer       user_data)
{
    TrayappsApplication *self = user_data;

    g_assert (TRAYAPPS_IS_APPLICATION (self));

    g_application_quit (G_APPLICATION (self));
}

static void
trayapps_application_preferences_action (GSimpleAction *action,
                                          GVariant      *parameter,
                                          gpointer       user_data)
{
    TrayappsApplication *self = user_data;
    GtkWindow *parent;

    g_assert (TRAYAPPS_IS_APPLICATION (self));

    parent = gtk_application_get_active_window (GTK_APPLICATION (self));

    if (parent == NULL)
    {
        parent = g_object_new (TRAYAPPS_TYPE_WINDOW,
                               "application", self,
                               NULL);
    }

    if (self->preferences_dialog == NULL)
    {
        self->preferences_dialog =
            trayapps_preferences_window_new (self->settings);

        g_object_ref_sink (self->preferences_dialog);
    }

    adw_dialog_present (ADW_DIALOG (self->preferences_dialog),
                        GTK_WIDGET (parent));
}

static void
trayapps_application_keep_background (GSimpleAction *action,
                                       GVariant      *parameter,
                                       gpointer       user_data)
{
    TrayappsApplication *self = user_data;
    gboolean enabled;

    g_assert (TRAYAPPS_IS_APPLICATION (self));

    enabled = !g_settings_get_boolean (self->settings, "keep-background");

    g_settings_set_boolean (self->settings, "keep-background", enabled);
    g_simple_action_set_state (action, g_variant_new_boolean (enabled));
}

static void
trayapps_application_start_at_login (GSimpleAction *action,
                                      GVariant      *parameter,
                                      gpointer       user_data)
{
    TrayappsApplication *self = user_data;
    gboolean enabled;
    GError *error = NULL;

    g_assert (TRAYAPPS_IS_APPLICATION (self));

    enabled = !g_settings_get_boolean (self->settings, "start-at-login");

    if (!trayapps_autostart_set_enabled (enabled, &error))
    {
        g_warning ("Could not update autostart: %s", error->message);
        g_clear_error (&error);
        return;
    }

    g_settings_set_boolean (self->settings, "start-at-login", enabled);
    g_simple_action_set_state (action, g_variant_new_boolean (enabled));
}

static const GActionEntry app_actions[] = {
    { "quit", trayapps_application_quit_action },
    { "about", trayapps_application_about_action },
    { "preferences", trayapps_application_preferences_action },
};

static void
on_start_at_login_changed (GSettings *settings,
                           gchar     *key,
                           gpointer   user_data)
{
    gboolean enabled;
    GError *error = NULL;

    enabled = g_settings_get_boolean (settings, "start-at-login");

    if (!trayapps_autostart_set_enabled (enabled, &error))
    {
        g_warning ("Could not update autostart: %s", error->message);
        g_clear_error (&error);
    }
}

static void
trayapps_application_startup (GApplication *app)
{
    TrayappsApplication *self = TRAYAPPS_APPLICATION (app);
    GSimpleAction *action;
    GError *error = NULL;
    gboolean enabled;

    G_APPLICATION_CLASS (trayapps_application_parent_class)->startup (app);

    self->settings = g_settings_new ("io.github.pantelismn.TrayApps");

    action = G_SIMPLE_ACTION (
        g_action_map_lookup_action (G_ACTION_MAP (self), "keep-background"));

    enabled = g_settings_get_boolean (self->settings, "keep-background");
    g_simple_action_set_state (action, g_variant_new_boolean (enabled));

    action = G_SIMPLE_ACTION (
        g_action_map_lookup_action (G_ACTION_MAP (self), "start-at-login"));

    enabled = g_settings_get_boolean (self->settings, "start-at-login");
    g_simple_action_set_state (action, g_variant_new_boolean (enabled));

    if (!trayapps_autostart_set_enabled (enabled, &error))
    {
        g_warning ("Could not synchronize autostart: %s", error->message);
        g_clear_error (&error);
    }

    g_signal_connect_object (self->settings,
                             "changed::start-at-login",
                             G_CALLBACK (on_start_at_login_changed),
                             self,
                             0);

    if (!status_notifier_watcher_start (&error))
    {
        g_warning ("Could not start StatusNotifierWatcher: %s",
                   error->message);
        g_clear_error (&error);
    }
    else
    {
        g_application_hold (app);
    }
}

static void
trayapps_application_shutdown (GApplication *app)
{
    TrayappsApplication *self = TRAYAPPS_APPLICATION (app);

    status_notifier_watcher_stop ();

    g_application_release (app);

    g_clear_object (&self->preferences_dialog);
    g_clear_object (&self->settings);

    G_APPLICATION_CLASS (trayapps_application_parent_class)->shutdown (app);
}

static void
trayapps_application_init (TrayappsApplication *self)
{
    GSimpleAction *keep_background_action;
    GSimpleAction *start_at_login_action;

    g_action_map_add_action_entries (G_ACTION_MAP (self),
                                     app_actions,
                                     G_N_ELEMENTS (app_actions),
                                     self);

    keep_background_action = g_simple_action_new_stateful (
        "keep-background",
        NULL,
        g_variant_new_boolean (TRUE)
    );

    g_signal_connect (keep_background_action,
                      "activate",
                      G_CALLBACK (trayapps_application_keep_background),
                      self);

    g_action_map_add_action (G_ACTION_MAP (self),
                             G_ACTION (keep_background_action));

    g_object_unref (keep_background_action);

    start_at_login_action = g_simple_action_new_stateful (
        "start-at-login",
        NULL,
        g_variant_new_boolean (TRUE)
    );

    g_signal_connect (start_at_login_action,
                      "activate",
                      G_CALLBACK (trayapps_application_start_at_login),
                      self);

    g_action_map_add_action (G_ACTION_MAP (self),
                             G_ACTION (start_at_login_action));

    g_object_unref (start_at_login_action);

    gtk_application_set_accels_for_action (GTK_APPLICATION (self),
                                           "app.quit",
                                           (const char *[]) { "<control>q", NULL });
}
