#pragma once

#include <glib.h>

G_BEGIN_DECLS

gboolean trayapps_autostart_set_enabled (gboolean  enabled,
                                         GError  **error);

G_END_DECLS
