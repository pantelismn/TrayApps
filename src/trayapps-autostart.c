#include "config.h"

#include <errno.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "trayapps-autostart.h"

#define AUTOSTART_FILENAME \
    "io.github.pantelismn.TrayApps.desktop"

#define AUTOSTART_DISABLED_FILENAME \
    "io.github.pantelismn.TrayApps.desktop.disabled"

static gchar *
create_autostart_contents (void)
{
    const gchar *flatpak_id;
    const gchar *exec;

    flatpak_id = g_getenv ("FLATPAK_ID");

    if (flatpak_id != NULL)
        exec = "flatpak run io.github.pantelismn.TrayApps --gapplication-service";
    else
        exec = "trayapps --gapplication-service";

    return g_strdup_printf (
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=Tray Apps\n"
        "Comment=Run Tray Apps in the background\n"
        "Exec=%s\n"
        "Terminal=false\n"
        "NoDisplay=true\n"
        "X-GNOME-Autostart-enabled=true\n"
        "DBusActivatable=false\n",
        exec
    );
}

gboolean
trayapps_autostart_set_enabled (gboolean  enabled,
                               GError  **error)
{
    const gchar *host_config_dir;
    g_autofree gchar *config_dir = NULL;
    g_autofree gchar *autostart_dir = NULL;
    g_autofree gchar *enabled_path = NULL;
    g_autofree gchar *disabled_path = NULL;
    g_autofree gchar *temporary_path = NULL;
    g_autofree gchar *contents = NULL;

    if (g_getenv ("FLATPAK_ID") != NULL)
    {
        host_config_dir = g_getenv ("HOST_XDG_CONFIG_HOME");

        if (host_config_dir != NULL && *host_config_dir != '\0')
            config_dir = g_strdup (host_config_dir);
        else
            config_dir = g_build_filename (
                g_get_home_dir (), ".config", NULL);
    }
    else
    {
        config_dir = g_strdup (g_get_user_config_dir ());
    }

    autostart_dir = g_build_filename (
        config_dir, "autostart", NULL);

    enabled_path = g_build_filename (
        autostart_dir, AUTOSTART_FILENAME, NULL);

    disabled_path = g_build_filename (
        autostart_dir, AUTOSTART_DISABLED_FILENAME, NULL);

    if (!enabled)
    {
        if (g_file_test (enabled_path, G_FILE_TEST_EXISTS))
        {
            if (g_rename (enabled_path, disabled_path) != 0)
            {
                g_set_error (
                    error,
                    G_FILE_ERROR,
                    g_file_error_from_errno (errno),
                    "Could not disable TrayApps autostart: %s",
                    g_strerror (errno)
                );

                return FALSE;
            }
        }

        return TRUE;
    }

    if (g_file_test (enabled_path, G_FILE_TEST_EXISTS))
        return TRUE;

    if (g_file_test (disabled_path, G_FILE_TEST_EXISTS))
    {
        if (g_rename (disabled_path, enabled_path) != 0)
        {
            g_set_error (
                error,
                G_FILE_ERROR,
                g_file_error_from_errno (errno),
                "Could not enable TrayApps autostart: %s",
                g_strerror (errno)
            );

            return FALSE;
        }

        return TRUE;
    }

    if (g_mkdir_with_parents (autostart_dir, 0700) != 0)
    {
        g_set_error (
            error,
            G_FILE_ERROR,
            g_file_error_from_errno (errno),
            "Could not create autostart directory: %s",
            g_strerror (errno)
        );

        return FALSE;
    }

    contents = create_autostart_contents ();
    temporary_path = g_strconcat (enabled_path, ".tmp", NULL);

    if (!g_file_set_contents (temporary_path, contents, -1, error))
    {
        g_unlink (temporary_path);
        return FALSE;
    }
    if (g_rename (temporary_path, enabled_path) != 0)
    {
        g_set_error (
            error,
            G_FILE_ERROR,
            g_file_error_from_errno (errno),
            "Could not install TrayApps autostart entry: %s",
            g_strerror (errno)
        );

        g_unlink (temporary_path);
        return FALSE;
    }

    return TRUE;
}
