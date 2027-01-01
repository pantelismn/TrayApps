
/* trayapps-window.c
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

#include "trayapps-window.h"
#include "status-notifier-watcher.h"

struct _TrayappsWindow
{
    AdwApplicationWindow parent_instance;

    AdwStatusPage *empty_page;
    GtkListBox *application_list;
    GtkButton *refresh_button;

    GDBusConnection *bus_connection;
    guint signal_subscription_id;
};

G_DEFINE_FINAL_TYPE (TrayappsWindow, trayapps_window, ADW_TYPE_APPLICATION_WINDOW)


typedef struct
{
    GDBusConnection *connection;
    gchar *service;
    gchar *menu_path;
    gint item_id;
} MenuActionData;


typedef struct
{
    GDBusConnection *connection;
    gchar *service;
    gchar *menu_path;
    guint signal_subscription_id;
} MenuView;


static void request_menu_layout (GtkWidget *button);


static void
menu_action_data_free (gpointer user_data,
                       GClosure *closure)
{
    MenuActionData *data = user_data;

    g_clear_object (&data->connection);
    g_free (data->service);
    g_free (data->menu_path);
    g_free (data);
}

static void
menu_item_activated (GSimpleAction *action,
                     GVariant *parameter,
                     gpointer user_data)
{
    MenuActionData *data = user_data;
    GVariant *reply;
    GError *error = NULL;

    reply = g_dbus_connection_call_sync (
        data->connection,
        data->service,
        data->menu_path,
        "com.canonical.dbusmenu",
        "Event",
        g_variant_new (
            "(isvu)",
            data->item_id,
            "clicked",
            g_variant_new_string (""),
            (guint32) (g_get_real_time () / 1000)
        ),
        NULL,
        G_DBUS_CALL_FLAGS_NONE,
        3000,
        NULL,
        &error
    );

    g_clear_pointer (&reply, g_variant_unref);

    if (error != NULL)
    {
        g_warning (
            "Could not activate menu item %d for %s: %s",
            data->item_id,
            data->service,
            error->message
        );

        g_clear_error (&error);
    }
}


static void
menu_view_free (gpointer user_data)
{
    MenuView *view = user_data;

    if (view->signal_subscription_id != 0)
    {
        g_dbus_connection_signal_unsubscribe (
            view->connection,
            view->signal_subscription_id
        );
    }

    g_clear_object (&view->connection);

    g_free (view->service);
    g_free (view->menu_path);
    g_free (view);
}


static GdkTexture *
load_icon_from_pixmap (GVariant *icon_pixmap)
{
    GVariant *selected_pixmap = NULL;
    GVariant *bytes_value;
    GVariant *width_value;
    GVariant *height_value;
    GBytes *bytes;
    GdkTexture *texture;
    const guint8 *source_data;
    guint8 *rgba_data;
    gint width;
    gint height;
    gsize n_bytes;
    gsize i;

    if (icon_pixmap == NULL)
        return NULL;

    /* Find the preferred pixmap size. */
    for (guint target = 32; target >= 16; target -= 16)
    {
        for (i = 0; i < g_variant_n_children (icon_pixmap); i++)
        {
            GVariant *pixmap;

            pixmap = g_variant_get_child_value (icon_pixmap, i);

            width_value = g_variant_get_child_value (pixmap, 0);
            height_value = g_variant_get_child_value (pixmap, 1);

            width = g_variant_get_int32 (width_value);
            height = g_variant_get_int32 (height_value);

            g_variant_unref (width_value);
            g_variant_unref (height_value);

            if (width == (gint) target && height == (gint) target)
            {
                selected_pixmap = pixmap;
                break;
            }

            g_variant_unref (pixmap);
        }

        if (selected_pixmap != NULL)
            break;

        if (target == 16)
            break;
    }

    /* If none of the preferred sizes exists, use the first entry. */
    if (selected_pixmap == NULL &&
        g_variant_n_children (icon_pixmap) > 0)
    {
        selected_pixmap = g_variant_get_child_value (icon_pixmap, 0);
    }

    if (selected_pixmap == NULL)
        return NULL;

    bytes_value = g_variant_get_child_value (selected_pixmap, 2);

    source_data = g_variant_get_fixed_array (
        bytes_value,
        &n_bytes,
        sizeof (guint8)
    );

    width_value = g_variant_get_child_value (selected_pixmap, 0);
    height_value = g_variant_get_child_value (selected_pixmap, 1);

    width = g_variant_get_int32 (width_value);
    height = g_variant_get_int32 (height_value);

    g_variant_unref (width_value);
    g_variant_unref (height_value);

    if (width <= 0 || height <= 0 ||
        n_bytes != (gsize) width * height * 4)
    {
        g_variant_unref (bytes_value);
        g_variant_unref (selected_pixmap);
        return NULL;
    }

    rgba_data = g_malloc (n_bytes);

    /* Convert ARGB32 bytes to RGBA. */
    for (i = 0; i < n_bytes; i += 4)
    {
        rgba_data[i]     = source_data[i + 1];
        rgba_data[i + 1] = source_data[i + 2];
        rgba_data[i + 2] = source_data[i + 3];
        rgba_data[i + 3] = source_data[i];
    }

    bytes = g_bytes_new_take (rgba_data, n_bytes);

    texture = gdk_memory_texture_new (
        width,
        height,
        GDK_MEMORY_R8G8B8A8,
        bytes,
        width * 4
    );

    g_bytes_unref (bytes);
    g_variant_unref (bytes_value);
    g_variant_unref (selected_pixmap);

    return texture;
}


/* Build a GTK menu recursively from a dbusmenu layout node. */
static void
build_dbus_menu_items (GMenu *menu,
                       GVariant *layout,
                       GSimpleActionGroup *action_group,
                       GDBusConnection *connection,
                       const gchar *service,
                       const gchar *menu_path,
                       const gchar *action_prefix)
{
    GVariant *id_value;
    GVariant *properties;
    GVariant *children;
    GMenuItem *menu_item;

    gint item_id;
    const gchar *label = NULL;
    const gchar *type = NULL;
    const gchar *children_display = NULL;

    gboolean enabled = TRUE;
    gboolean visible = TRUE;

    id_value = g_variant_get_child_value (layout, 0);
    properties = g_variant_get_child_value (layout, 1);
    children = g_variant_get_child_value (layout, 2);

    item_id = g_variant_get_int32 (id_value);

    g_variant_lookup (properties, "label", "&s", &label);
    g_variant_lookup (properties, "type", "&s", &type);
    g_variant_lookup (
        properties,
        "children-display",
        "&s",
        &children_display
    );

    g_variant_lookup (properties, "enabled", "b", &enabled);
    g_variant_lookup (properties, "visible", "b", &visible);

    if (!visible)
        goto cleanup;

    if (g_strcmp0 (type, "separator") == 0)
    {
        GMenu *empty_section = g_menu_new ();

        g_menu_append_section (
            menu,
            NULL,
            G_MENU_MODEL (empty_section)
        );

        g_object_unref (empty_section);
        goto cleanup;
    }

    if (label == NULL)
        label = "";

    menu_item = g_menu_item_new (label, NULL);

    /* Build submenus recursively. */
    if (g_strcmp0 (children_display, "submenu") == 0)
    {
        GMenu *submenu = g_menu_new ();

        for (gsize i = 0; i < g_variant_n_children (children); i++)
        {
            GVariant *child_wrapper;
            GVariant *child_layout;

            child_wrapper = g_variant_get_child_value (children, i);
            child_layout = g_variant_get_variant (child_wrapper);

            build_dbus_menu_items (
                submenu,
                child_layout,
                action_group,
                connection,
                service,
                menu_path,
                action_prefix
            );

            g_variant_unref (child_layout);
            g_variant_unref (child_wrapper);
        }

        g_menu_item_set_submenu (
            menu_item,
            G_MENU_MODEL (submenu)
        );

        g_object_unref (submenu);
    }
    else
    {
        gchar *action_name;
        gchar *detailed_action;
        GSimpleAction *action;
        MenuActionData *data;

        action_name = g_strdup_printf (
            "%sitem_%d",
            action_prefix,
            item_id
        );

        detailed_action = g_strdup_printf (
            "tray.%s",
            action_name
        );

        action = g_simple_action_new (action_name, NULL);

        data = g_new0 (MenuActionData, 1);
        data->connection = g_object_ref (connection);
        data->service = g_strdup (service);
        data->menu_path = g_strdup (menu_path);
        data->item_id = item_id;

        g_signal_connect_data (
            action,
            "activate",
            G_CALLBACK (menu_item_activated),
            data,
            menu_action_data_free,
            0
        );

        g_simple_action_set_enabled (action, enabled);

        g_action_map_add_action (
            G_ACTION_MAP (action_group),
            G_ACTION (action)
        );

        g_menu_item_set_action_and_target (
            menu_item,
            detailed_action,
            NULL
        );

        g_object_unref (action);

        g_free (action_name);
        g_free (detailed_action);
    }

    g_menu_append_item (menu, menu_item);
    g_object_unref (menu_item);

cleanup:
    g_variant_unref (id_value);
    g_variant_unref (properties);
    g_variant_unref (children);
}


/* Replace the GTK menu and its actions using a new D-Bus layout. */
static void
apply_menu_layout (GtkWidget *button,
                   GVariant *reply)
{
    MenuView *view;
    GVariant *layout;
    GVariant *root_children;
    GMenu *menu;
    GSimpleActionGroup *action_group;
    gchar *action_prefix;

    view = g_object_get_data (
        G_OBJECT (button),
        "trayapps-menu-view"
    );

    if (view == NULL)
        return;

    layout = g_variant_get_child_value (reply, 1);

    menu = g_menu_new ();
    action_group = g_simple_action_group_new ();

    action_prefix = g_strdup_printf (
        "item_%u_",
        g_str_hash (view->service)
    );

    /* Skip the root node: display its children directly. */
    root_children = g_variant_get_child_value (layout, 2);

    for (gsize i = 0; i < g_variant_n_children (root_children); i++)
    {
        GVariant *child_wrapper;
        GVariant *child_layout;

        child_wrapper = g_variant_get_child_value (root_children, i);
        child_layout = g_variant_get_variant (child_wrapper);

        build_dbus_menu_items (
            menu,
            child_layout,
            action_group,
            view->connection,
            view->service,
            view->menu_path,
            action_prefix
        );

        g_variant_unref (child_layout);
        g_variant_unref (child_wrapper);
    }

    gtk_menu_button_set_menu_model (
        GTK_MENU_BUTTON (button),
        G_MENU_MODEL (menu)
    );

    gtk_widget_insert_action_group (
        button,
        "tray",
        G_ACTION_GROUP (action_group)
    );

    g_free (action_prefix);

    g_object_unref (action_group);
    g_object_unref (menu);
    g_variant_unref (root_children);
    g_variant_unref (layout);
}


/* Called when an asynchronous GetLayout request completes. */
static void
on_menu_layout_ready (GObject *source_object,
                      GAsyncResult *result,
                      gpointer user_data)
{
    GtkWidget *button = GTK_WIDGET (user_data);
    GError *error = NULL;
    GVariant *reply;

    reply = g_dbus_connection_call_finish (
        G_DBUS_CONNECTION (source_object),
        result,
        &error
    );

    if (reply == NULL)
    {
        MenuView *view;

        view = g_object_get_data (
            G_OBJECT (button),
            "trayapps-menu-view"
        );

        if (view != NULL)
        {
            g_debug (
                "Could not update menu layout for %s: %s",
                view->service,
                error->message
            );
        }

        g_clear_error (&error);
        g_object_unref (button);
        return;
    }

    apply_menu_layout (button, reply);

    g_variant_unref (reply);
    g_object_unref (button);
}


/* Request the complete current menu layout asynchronously. */
static void
request_menu_layout (GtkWidget *button)
{
    MenuView *view;

    view = g_object_get_data (
        G_OBJECT (button),
        "trayapps-menu-view"
    );

    if (view == NULL)
        return;

    g_dbus_connection_call (
        view->connection,
        view->service,
        view->menu_path,
        "com.canonical.dbusmenu",
        "GetLayout",
        g_variant_new (
            "(ii@as)",
            0,
            -1,
            g_variant_new_strv (NULL, 0)
        ),
        G_VARIANT_TYPE ("(u(ia{sv}av))"),
        G_DBUS_CALL_FLAGS_NONE,
        3000,
        NULL,
        on_menu_layout_ready,
        g_object_ref (button)
    );
}


/* Handle a menu layout change announced by the application. */
static void
on_menu_layout_updated (GDBusConnection *connection,
                        const gchar *sender_name,
                        const gchar *object_path,
                        const gchar *interface_name,
                        const gchar *signal_name,
                        GVariant *parameters,
                        gpointer user_data)
{
    GtkWidget *button = GTK_WIDGET (user_data);
    guint revision;
    gint parent_id;

    g_variant_get (parameters, "(ui)", &revision, &parent_id);

    g_debug (
        "Menu layout updated for %s: revision %u, parent %d",
        sender_name,
        revision,
        parent_id
    );

    request_menu_layout (button);
}


/* Called when AboutToShow completes. */
static void
on_about_to_show_ready (GObject *source_object,
                        GAsyncResult *result,
                        gpointer user_data)
{
    GtkWidget *button = GTK_WIDGET (user_data);
    GError *error = NULL;
    GVariant *reply;

    reply = g_dbus_connection_call_finish (
        G_DBUS_CONNECTION (source_object),
        result,
        &error
    );

    if (reply == NULL)
    {
        g_debug (
            "AboutToShow failed: %s",
            error->message
        );

        g_clear_error (&error);
        g_object_unref (button);
        return;
    }

    {
        gboolean need_update;

        g_variant_get (reply, "(b)", &need_update);

        if (need_update)
        {
            g_debug ("Menu requested an update before display");
            request_menu_layout (button);
        }
    }

    g_variant_unref (reply);
    g_object_unref (button);
}


/* Ask the application whether its menu needs updating before display. */
static void
on_menu_button_active_changed (GtkMenuButton *menu_button,
                               GParamSpec *pspec,
                               gpointer user_data)
{
    GtkWidget *button = GTK_WIDGET (menu_button);
    MenuView *view;

    if (!gtk_menu_button_get_active (menu_button))
        return;

    view = g_object_get_data (
        G_OBJECT (button),
        "trayapps-menu-view"
    );

    if (view == NULL)
        return;

    g_dbus_connection_call (
        view->connection,
        view->service,
        view->menu_path,
        "com.canonical.dbusmenu",
        "AboutToShow",
        g_variant_new ("(i)", 0),
        G_VARIANT_TYPE ("(b)"),
        G_DBUS_CALL_FLAGS_NONE,
        3000,
        NULL,
        on_about_to_show_ready,
        g_object_ref (button)
    );
}


static GtkWidget *
create_dbus_menu_button (TrayappsWindow *self,
                         StatusNotifierItem *item)
{
    GError *error = NULL;
    GVariant *reply;
    GtkWidget *button;
    MenuView *view;

    if (item->menu_path == NULL || self->bus_connection == NULL)
        return NULL;

    button = gtk_menu_button_new ();

    gtk_menu_button_set_icon_name (
        GTK_MENU_BUTTON (button),
        "open-menu-symbolic"
    );

    gtk_widget_set_tooltip_text (button, "Application menu");

    view = g_new0 (MenuView, 1);
    view->connection = g_object_ref (self->bus_connection);
    view->service = g_strdup (item->service);
    view->menu_path = g_strdup (item->menu_path);

    g_object_set_data_full (
        G_OBJECT (button),
        "trayapps-menu-view",
        view,
        menu_view_free
    );

    /* Subscribe to menu layout changes before fetching the initial layout. */
    view->signal_subscription_id =
        g_dbus_connection_signal_subscribe (
            view->connection,
            view->service,
            "com.canonical.dbusmenu",
            "LayoutUpdated",
            view->menu_path,
            NULL,
            G_DBUS_SIGNAL_FLAGS_NONE,
            on_menu_layout_updated,
            button,
            NULL
        );

    /* Ask the application to prepare its menu. */
    reply = g_dbus_connection_call_sync (
        view->connection,
        view->service,
        view->menu_path,
        "com.canonical.dbusmenu",
        "AboutToShow",
        g_variant_new ("(i)", 0),
        G_VARIANT_TYPE ("(b)"),
        G_DBUS_CALL_FLAGS_NONE,
        3000,
        NULL,
        &error
    );

    if (reply == NULL)
    {
        g_debug (
            "AboutToShow failed for %s: %s",
            item->service,
            error->message
        );

        g_clear_error (&error);
    }
    else
    {
        gboolean need_update;

        g_variant_get (reply, "(b)", &need_update);
        g_variant_unref (reply);

        if (need_update)
            g_debug ("Menu update requested by %s", item->service);
    }

    /* Request the initial complete menu layout. */
    reply = g_dbus_connection_call_sync (
        view->connection,
        view->service,
        view->menu_path,
        "com.canonical.dbusmenu",
        "GetLayout",
        g_variant_new (
            "(ii@as)",
            0,
            -1,
            g_variant_new_strv (NULL, 0)
        ),
        G_VARIANT_TYPE ("(u(ia{sv}av))"),
        G_DBUS_CALL_FLAGS_NONE,
        3000,
        NULL,
        &error
    );

    if (reply == NULL)
    {
        g_warning (
            "Could not get menu layout for %s: %s",
            item->service,
            error->message
        );

        g_clear_error (&error);

        g_object_unref (button);
        return NULL;
    }

    apply_menu_layout (button, reply);

    g_variant_unref (reply);

    /* Request updates whenever the menu is opened. */
    g_signal_connect (
        button,
        "notify::active",
        G_CALLBACK (on_menu_button_active_changed),
        NULL
    );

    return button;
}


static void
refresh_application_list (TrayappsWindow *self)
{
    GPtrArray *items;
    guint i;

    /* Remove the previous rows. */
    GtkWidget *child = gtk_widget_get_first_child (
        GTK_WIDGET (self->application_list)
    );

    while (child != NULL)
    {
        gtk_list_box_remove (self->application_list, child);

        child = gtk_widget_get_first_child (
            GTK_WIDGET (self->application_list)
        );
    }

    /* Get the currently registered items. */
    items = status_notifier_watcher_get_items ();

    /* Add one row for each registered item. */
    for (i = 0; i < items->len; i++)
    {
        StatusNotifierItem *item;
        GtkWidget *box;
        GtkWidget *image;
        GtkWidget *label;
        GtkWidget *menu_button;
        gboolean icon_loaded = FALSE;

        item = g_ptr_array_index (items, i);

        g_message (
            "Item: %s, icon: %s, path: %s",
            item->display_name,
            item->icon_name != NULL ? item->icon_name : "(null)",
            item->icon_theme_path != NULL ? item->icon_theme_path : "(null)"
        );

        box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);

        gtk_widget_set_margin_top (box, 12);
        gtk_widget_set_margin_bottom (box, 12);
        gtk_widget_set_margin_start (box, 12);
        gtk_widget_set_margin_end (box, 12);

        image = gtk_image_new ();

        /* Try loading the icon directly from its theme path. */
        if (item->icon_theme_path != NULL &&
            item->icon_name != NULL)
        {
            const gchar *extensions[] = {
                ".png",
                ".svg",
                ".xpm",
                NULL
            };

            for (guint j = 0; extensions[j] != NULL; j++)
            {
                gchar *icon_path;

                icon_path = g_strconcat (
                    item->icon_theme_path,
                    G_DIR_SEPARATOR_S,
                    item->icon_name,
                    extensions[j],
                    NULL
                );

                if (g_file_test (icon_path, G_FILE_TEST_IS_REGULAR))
                {
                    gtk_image_set_from_file (
                        GTK_IMAGE (image),
                        icon_path
                    );

                    icon_loaded = TRUE;
                    g_free (icon_path);
                    break;
                }

                g_free (icon_path);
            }
        }

        /* Try loading the icon from the current GTK icon theme. */
        if (!icon_loaded && item->icon_name != NULL)
        {
            GtkIconTheme *icon_theme;
            GtkIconPaintable *icon_paintable;

            icon_theme = gtk_icon_theme_get_for_display (
                gdk_display_get_default ()
            );

            g_message (
                "GTK icon theme lookup for '%s': %s",
                item->icon_name,
                gtk_icon_theme_has_icon (
                    icon_theme,
                    item->icon_name
                ) ? "available" : "not available"
            );

            if (gtk_icon_theme_has_icon (
                    icon_theme,
                    item->icon_name))
            {
                icon_paintable = gtk_icon_theme_lookup_icon (
                    icon_theme,
                    item->icon_name,
                    NULL,
                    32,
                    1,
                    GTK_TEXT_DIR_NONE,
                    GTK_ICON_LOOKUP_PRELOAD
                );

                g_message (
                    "GTK returned an icon paintable for '%s'",
                    item->icon_name
                );

                gtk_image_set_from_paintable (
                    GTK_IMAGE (image),
                    GDK_PAINTABLE (icon_paintable)
                );

                g_object_unref (icon_paintable);
                icon_loaded = TRUE;
            }
        }

        if (!icon_loaded && item->icon_pixmap != NULL)
        {
            GdkTexture *texture;

            texture = load_icon_from_pixmap (item->icon_pixmap);

            if (texture != NULL)
            {
                gtk_image_set_from_paintable (
                    GTK_IMAGE (image),
                    GDK_PAINTABLE (texture)
                );

                g_object_unref (texture);
                icon_loaded = TRUE;
            }
        }

        if (!icon_loaded)
        {
            gtk_image_set_from_icon_name (
                GTK_IMAGE (image),
                "application-x-executable"
            );
        }

        gtk_image_set_pixel_size (GTK_IMAGE (image), 32);

        label = gtk_label_new (item->display_name);
        gtk_label_set_xalign (GTK_LABEL (label), 0.0);
        gtk_widget_set_hexpand (label, TRUE);

        gtk_box_append (GTK_BOX (box), image);
        gtk_box_append (GTK_BOX (box), label);

        /* Add the application's D-Bus menu, if it provides one. */
        menu_button = create_dbus_menu_button (self, item);

        if (menu_button != NULL)
        {
            gtk_widget_set_halign (menu_button, GTK_ALIGN_END);
            gtk_box_append (GTK_BOX (box), menu_button);
        }

        gtk_list_box_append (self->application_list, box);
    }

    /* Show the empty page only when there are no items. */
    gtk_widget_set_visible (
        GTK_WIDGET (self->empty_page),
        items->len == 0
    );

    gtk_widget_set_visible (
        GTK_WIDGET (self->application_list),
        items->len > 0
    );

    g_ptr_array_unref (items);
}


static void
on_items_changed (gpointer user_data)
{
    TrayappsWindow *self = TRAYAPPS_WINDOW (user_data);

    g_message ("Watcher notified the window: items changed");

    refresh_application_list (self);
}


static void
refresh_button_clicked (GtkButton *button,
                        TrayappsWindow *self)
{
    refresh_application_list (self);
}


static void
on_item_registered (
    GDBusConnection *connection,
    const gchar *sender_name,
    const gchar *object_path,
    const gchar *interface_name,
    const gchar *signal_name,
    GVariant *parameters,
    gpointer user_data
)
{
    TrayappsWindow *self = TRAYAPPS_WINDOW (user_data);

    refresh_application_list (self);
}


/* Hide the window or quit, depending on the user's preference. */
static gboolean
on_window_close_request (GtkWindow *window,
                         gpointer   user_data)
{
    GtkApplication *app;
    g_autoptr(GSettings) settings = NULL;
    gboolean keep_background;

    app = gtk_window_get_application (window);

    settings = g_settings_new ("io.github.pantelismn.TrayApps");

    keep_background = g_settings_get_boolean (
        settings,
        "keep-background"
    );

    if (keep_background)
    {
        gtk_widget_set_visible (GTK_WIDGET (window), FALSE);
    }
    else
    {
        g_application_quit (G_APPLICATION (app));
    }

    return TRUE;
}


static void
trayapps_window_dispose (GObject *object)
{
    TrayappsWindow *self = TRAYAPPS_WINDOW (object);

    status_notifier_watcher_set_items_changed_callback (
        NULL,
        NULL
    );

    if (self->signal_subscription_id != 0 &&
        self->bus_connection != NULL)
    {
        g_dbus_connection_signal_unsubscribe (
            self->bus_connection,
            self->signal_subscription_id
        );

        self->signal_subscription_id = 0;
    }

    g_clear_object (&self->bus_connection);

    G_OBJECT_CLASS (trayapps_window_parent_class)->dispose (object);
}


static void
trayapps_window_class_init (TrayappsWindowClass *klass)
{
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->dispose = trayapps_window_dispose;

    gtk_widget_class_set_template_from_resource (
        widget_class,
        "/io/github/pantelismn/TrayApps/trayapps-window.ui"
    );

    gtk_widget_class_bind_template_child (
        widget_class, TrayappsWindow, empty_page
    );

    gtk_widget_class_bind_template_child (
        widget_class, TrayappsWindow, application_list
    );

    gtk_widget_class_bind_template_child (
        widget_class, TrayappsWindow, refresh_button
    );
}


static void
trayapps_window_init (TrayappsWindow *self)
{
    GError *error = NULL;

    gtk_widget_init_template (GTK_WIDGET (self));

    /* Handle the window's close button. */
    g_signal_connect (
        self,
        "close-request",
        G_CALLBACK (on_window_close_request),
        NULL
    );

    /* Receive notifications when item properties are updated. */
    status_notifier_watcher_set_items_changed_callback (
        on_items_changed,
        self
    );

    /* Connect to the session bus. */
    self->bus_connection = g_bus_get_sync (
        G_BUS_TYPE_SESSION,
        NULL,
        &error
    );

    if (self->bus_connection != NULL)
    {
        self->signal_subscription_id =
            g_dbus_connection_signal_subscribe (
                self->bus_connection,
                "org.kde.StatusNotifierWatcher",
                "org.kde.StatusNotifierWatcher",
                "StatusNotifierItemRegistered",
                "/StatusNotifierWatcher",
                NULL,
                G_DBUS_SIGNAL_FLAGS_NONE,
                on_item_registered,
                self,
                NULL
            );
    }
    else
    {
        g_warning (
            "Could not connect to session bus: %s",
            error->message
        );

        g_clear_error (&error);
    }

    /* Connect the refresh button. */
    g_signal_connect (
        self->refresh_button,
        "clicked",
        G_CALLBACK (refresh_button_clicked),
        self
    );

    /* Display items already registered. */
    refresh_application_list (self);
}

