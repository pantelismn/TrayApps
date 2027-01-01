#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

#define TRAYAPPS_TYPE_PREFERENCES_WINDOW (trayapps_preferences_window_get_type())

G_DECLARE_FINAL_TYPE (TrayappsPreferencesWindow,
                      trayapps_preferences_window,
                      TRAYAPPS,
                      PREFERENCES_WINDOW,
                      AdwPreferencesDialog)

TrayappsPreferencesWindow *
trayapps_preferences_window_new (GSettings *settings);

G_END_DECLS
