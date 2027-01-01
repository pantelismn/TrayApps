#include "config.h"

#include "trayapps-preferences-window.h"

struct _TrayappsPreferencesWindow
{
    AdwPreferencesDialog parent_instance;

    AdwSwitchRow *keep_background_row;
    AdwSwitchRow *start_at_login_row;
};

G_DEFINE_FINAL_TYPE (TrayappsPreferencesWindow,
                     trayapps_preferences_window,
                     ADW_TYPE_PREFERENCES_DIALOG)

static void
trayapps_preferences_window_class_init (TrayappsPreferencesWindowClass *klass)
{
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    gtk_widget_class_set_template_from_resource (
        widget_class,
        "/io/github/pantelismn/TrayApps/trayapps-preferences-window.ui"
    );

    gtk_widget_class_bind_template_child (
        widget_class,
        TrayappsPreferencesWindow,
        keep_background_row
    );

    gtk_widget_class_bind_template_child (
        widget_class,
        TrayappsPreferencesWindow,
        start_at_login_row
    );
}

static void
trayapps_preferences_window_init (TrayappsPreferencesWindow *self)
{
    gtk_widget_init_template (GTK_WIDGET (self));
}

TrayappsPreferencesWindow *
trayapps_preferences_window_new (GSettings *settings)
{
    TrayappsPreferencesWindow *self;

    g_return_val_if_fail (G_IS_SETTINGS (settings), NULL);

    self = g_object_new (TRAYAPPS_TYPE_PREFERENCES_WINDOW, NULL);

    if (self == NULL)
        return NULL;

    g_settings_bind (
        settings,
        "keep-background",
        self->keep_background_row,
        "active",
        G_SETTINGS_BIND_DEFAULT
    );

    g_settings_bind (
        settings,
        "start-at-login",
        self->start_at_login_row,
        "active",
        G_SETTINGS_BIND_DEFAULT
    );

    return self;
}
