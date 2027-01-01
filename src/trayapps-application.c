/* trayapps-application.c
 *
 * Copyright 2026 Pantelis
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "config.h"
#include <glib/gi18n.h>

#include "trayapps-application.h"
#include "trayapps-window.h"
#include "status-notifier-watcher.h"

struct _TrayappsApplication
{
	AdwApplication parent_instance;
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
	GtkWindow *window;

	g_assert (TRAYAPPS_IS_APPLICATION (app));

	window = gtk_application_get_active_window (GTK_APPLICATION (app));

	if (window == NULL)
		window = g_object_new (TRAYAPPS_TYPE_WINDOW,
		                       "application", app,
		                       NULL);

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

	adw_show_about_dialog (GTK_WIDGET (window),
	                       "application-name", "Tray Apps",
	                       "application-icon", "io.github.pantelismn.TrayApps",
	                       "developer-name", "Pantelis",
	                       "translator-credits", _("translator-credits"),
	                       "version", "0.1.0",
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

static const GActionEntry app_actions[] = {
	{ "quit", trayapps_application_quit_action },
	{ "about", trayapps_application_about_action },
};

static void
trayapps_application_startup (GApplication *app)
{
    GError *error = NULL;

    G_APPLICATION_CLASS (trayapps_application_parent_class)->startup (app);

    if (!status_notifier_watcher_start (&error))
    {
        g_warning (
            "Could not start StatusNotifierWatcher: %s",
            error->message
        );

        g_clear_error (&error);
    }
}

static void
trayapps_application_shutdown (GApplication *app)
{
    status_notifier_watcher_stop ();

    G_APPLICATION_CLASS (trayapps_application_parent_class)->shutdown (app);
}


static void
trayapps_application_init (TrayappsApplication *self)
{
	g_action_map_add_action_entries (G_ACTION_MAP (self),
	                                 app_actions,
	                                 G_N_ELEMENTS (app_actions),
	                                 self);
	gtk_application_set_accels_for_action (GTK_APPLICATION (self),
	                                       "app.quit",
	                                       (const char *[]) { "<control>q", NULL });
}

