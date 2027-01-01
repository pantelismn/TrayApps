#include "status-notifier-watcher.h"
#include <gtk/gtk.h>

static const gchar introspection_xml[] =
    "<node>"
    "  <interface name='org.kde.StatusNotifierWatcher'>"

    "    <method name='RegisterStatusNotifierItem'>"
    "      <arg type='s' name='service' direction='in'/>"
    "    </method>"

    "    <method name='RegisterStatusNotifierHost'>"
    "      <arg type='s' name='service' direction='in'/>"
    "    </method>"

    "    <signal name='StatusNotifierItemRegistered'>"
    "      <arg type='s' name='service'/>"
    "    </signal>"

    "    <signal name='StatusNotifierItemUnregistered'>"
    "      <arg type='s' name='service'/>"
    "    </signal>"

    "    <signal name='StatusNotifierHostRegistered'/>"
    "    <signal name='StatusNotifierHostUnregistered'/>"

    "    <property name='RegisteredStatusNotifierItems' type='as' access='read'/>"
    "    <property name='IsStatusNotifierHostRegistered' type='b' access='read'/>"
    "    <property name='ProtocolVersion' type='i' access='read'/>"

    "  </interface>"
    "</node>";

typedef struct
{
    gchar *service;
    gchar *object_path;
} PropertiesRequest;

static GDBusConnection *bus_connection = NULL;
static GDBusNodeInfo *introspection_data = NULL;
static guint registration_id = 0;
static gboolean name_owned = FALSE;
static GPtrArray *registered_items = NULL;
static gboolean host_registered = FALSE;

static StatusNotifierWatcherItemsChangedFunc items_changed_callback = NULL;
static gpointer items_changed_user_data = NULL;

static guint name_owner_changed_subscription_id = 0;


static void
properties_request_free (PropertiesRequest *request)
{
    if (request == NULL)
        return;

    g_free (request->service);
    g_free (request->object_path);
    g_free (request);
}


static StatusNotifierItem *
find_registered_item (const gchar *service,
                      const gchar *object_path)
{
    if (registered_items == NULL)
        return NULL;

    for (guint i = 0; i < registered_items->len; i++)
    {
        StatusNotifierItem *item;

        item = g_ptr_array_index (registered_items, i);

        if (g_strcmp0 (item->service, service) == 0 &&
            g_strcmp0 (item->object_path, object_path) == 0)
            return item;
    }

    return NULL;
}


static void
name_owner_changed (
    GDBusConnection *connection,
    const gchar *sender_name,
    const gchar *object_path,
    const gchar *interface_name,
    const gchar *signal_name,
    GVariant *parameters,
    gpointer user_data
)
{
    const gchar *name;
    const gchar *old_owner;
    const gchar *new_owner;

    g_variant_get (
        parameters,
        "(&s&s&s)",
        &name,
        &old_owner,
        &new_owner
    );

    /* Only handle names that have lost their owner. */
    if (old_owner[0] == '\0' || new_owner[0] != '\0')
        return;

    for (guint i = registered_items->len; i > 0; i--)
    {
        StatusNotifierItem *item;

        item = g_ptr_array_index (registered_items, i - 1);

        if (g_strcmp0 (item->service, name) == 0)
        {
            g_message (
                "Tray application disappeared: %s",
                item->display_name
            );

            g_ptr_array_remove_index (registered_items, i - 1);

            if (items_changed_callback != NULL)
                items_changed_callback (items_changed_user_data);
        }
    }
}


void
status_notifier_watcher_set_items_changed_callback (
    StatusNotifierWatcherItemsChangedFunc callback,
    gpointer user_data
)
{
    items_changed_callback = callback;
    items_changed_user_data = user_data;
}


void
status_notifier_item_free (StatusNotifierItem *item)
{
    if (item == NULL)
        return;

    g_free (item->service);
    g_free (item->object_path);
    g_free (item->display_name);
    g_free (item->id);
    g_free (item->icon_name);
    g_free (item->icon_theme_path);

    g_clear_pointer (&item->icon_pixmap, g_variant_unref);

    g_free (item->menu_path);
    g_free (item);
}


static StatusNotifierItem *
status_notifier_item_new (
    const gchar *sender,
    const gchar *service_or_path
)
{
    StatusNotifierItem *item;

    item = g_new0 (StatusNotifierItem, 1);

    if (g_str_has_prefix (service_or_path, "/"))
    {
        gchar *basename;

        item->service = g_strdup (sender);
        item->object_path = g_strdup (service_or_path);

        basename = g_path_get_basename (service_or_path);
        item->display_name = g_strdup (basename);

        g_free (basename);
    }
    else
    {
        const gchar *last_dot;

        item->service = g_strdup (service_or_path);
        item->object_path = g_strdup ("/StatusNotifierItem");

        last_dot = g_strrstr (service_or_path, ".");

        item->display_name = g_strdup (
            last_dot != NULL ? last_dot + 1 : service_or_path
        );
    }

    return item;
}


static void
status_notifier_item_properties_received (
    GObject *source_object,
    GAsyncResult *res,
    gpointer user_data
)
{
    PropertiesRequest *request = user_data;
    StatusNotifierItem *item;
    GVariant *reply;
    GVariant *properties;
    GVariant *value;
    GError *error = NULL;
    gboolean display_name_set = FALSE;

    reply = g_dbus_connection_call_finish (
        G_DBUS_CONNECTION (source_object),
        res,
        &error
    );

    item = find_registered_item (
        request->service,
        request->object_path
    );

    if (reply == NULL)
    {
        if (item != NULL)
        {
            g_warning (
                "Could not retrieve properties for %s: %s",
                item->display_name,
                error != NULL ? error->message : "Unknown error"
            );
        }

        g_clear_error (&error);
        properties_request_free (request);
        return;
    }

    if (item == NULL)
    {
        g_variant_unref (reply);
        properties_request_free (request);
        return;
    }

    g_variant_get (reply, "(@a{sv})", &properties);

    /* Retrieve Id. */
    value = g_variant_lookup_value (
        properties,
        "Id",
        G_VARIANT_TYPE_STRING
    );

    if (value != NULL)
    {
        const gchar *id = g_variant_get_string (value, NULL);

        if (id[0] != '\0')
        {
            g_free (item->id);
            item->id = g_strdup (id);
        }

        g_variant_unref (value);
    }

    /*
     * Retrieve Title.
     * Title has the highest priority for the display name.
     */
    value = g_variant_lookup_value (
        properties,
        "Title",
        G_VARIANT_TYPE_STRING
    );

    if (value != NULL)
    {
        const gchar *title = g_variant_get_string (value, NULL);

        if (title[0] != '\0')
        {
            g_free (item->display_name);
            item->display_name = g_strdup (title);
            display_name_set = TRUE;
        }

        g_variant_unref (value);
    }

    /*
     * Retrieve ToolTip title if Title is missing or empty.
     *
     * ToolTip has the type (sa(iiay)ss):
     *   0: Icon name
     *   1: Icon pixmap
     *   2: Tooltip title
     *   3: Tooltip description
     */
    if (!display_name_set)
    {
        value = g_variant_lookup_value (
            properties,
            "ToolTip",
            G_VARIANT_TYPE ("(sa(iiay)ss)")
        );

        if (value != NULL)
        {
            GVariant *tooltip_title_value;

            tooltip_title_value = g_variant_get_child_value (
                value,
                2
            );

            const gchar *tooltip_title = g_variant_get_string (
                tooltip_title_value,
                NULL
            );

            if (tooltip_title[0] != '\0')
            {
                g_free (item->display_name);
                item->display_name = g_strdup (tooltip_title);
                display_name_set = TRUE;
            }

            g_variant_unref (tooltip_title_value);
            g_variant_unref (value);
        }
    }

    /*
     * Fall back to Id if neither Title nor ToolTip title is available.
     */
    if (!display_name_set && item->id != NULL)
    {
        g_free (item->display_name);
        item->display_name = g_strdup (item->id);
    }

    /* Retrieve IconName. */
    value = g_variant_lookup_value (
        properties,
        "IconName",
        G_VARIANT_TYPE_STRING
    );

    if (value != NULL)
    {
        g_free (item->icon_name);
        item->icon_name = g_strdup (
            g_variant_get_string (value, NULL)
        );

        g_variant_unref (value);
    }

    /* Retrieve IconThemePath. */
    value = g_variant_lookup_value (
        properties,
        "IconThemePath",
        G_VARIANT_TYPE_STRING
    );

    if (value != NULL)
    {
        g_free (item->icon_theme_path);
        item->icon_theme_path = g_strdup (
            g_variant_get_string (value, NULL)
        );

        g_variant_unref (value);
    }

    /* Retrieve IconPixmap. */
    value = g_variant_lookup_value (
        properties,
        "IconPixmap",
        G_VARIANT_TYPE ("a(iiay)")
    );

    if (value != NULL)
    {
        for (gsize i = 0; i < g_variant_n_children (value); i++)
        {
            GVariant *pixmap;
            GVariant *width_value;
            GVariant *height_value;
            GVariant *bytes_value;
            gint width;
            gint height;
            gsize n_bytes;

            pixmap = g_variant_get_child_value (value, i);

            width_value = g_variant_get_child_value (pixmap, 0);
            height_value = g_variant_get_child_value (pixmap, 1);
            bytes_value = g_variant_get_child_value (pixmap, 2);

            width = g_variant_get_int32 (width_value);
            height = g_variant_get_int32 (height_value);

            g_variant_get_fixed_array (
                bytes_value,
                &n_bytes,
                sizeof (guint8)
            );

            g_message (
                "Pixmap for %s: %dx%d, %zu bytes",
                item->display_name,
                width,
                height,
                n_bytes
            );

            g_variant_unref (width_value);
            g_variant_unref (height_value);
            g_variant_unref (bytes_value);
            g_variant_unref (pixmap);
        }

        g_clear_pointer (&item->icon_pixmap, g_variant_unref);
        item->icon_pixmap = g_variant_ref (value);

        g_variant_unref (value);
    }

    /* Retrieve Menu. */
    {
        gchar *menu_path = NULL;

        if (g_variant_lookup (properties, "Menu", "o", &menu_path))
        {
            g_free (item->menu_path);
            item->menu_path = menu_path;
        }
    }

    /* Retrieve ItemIsMenu. */
    g_variant_lookup (
        properties,
        "ItemIsMenu",
        "b",
        &item->item_is_menu
    );

    g_message (
        "Tray icon for %s: name=%s, theme_path=%s, pixmap=%s",
        item->display_name,
        item->icon_name != NULL ? item->icon_name : "(none)",
        item->icon_theme_path != NULL ? item->icon_theme_path : "(none)",
        item->icon_pixmap != NULL ? "available" : "not available"
    );

    g_print (
        "Menu for %s: path=%s, item_is_menu=%d\n",
        item->display_name,
        item->menu_path != NULL ? item->menu_path : "(none)",
        item->item_is_menu
    );

    g_variant_unref (properties);
    g_variant_unref (reply);

    if (items_changed_callback != NULL)
        items_changed_callback (items_changed_user_data);

    properties_request_free (request);
}


static void
handle_method_call (
    GDBusConnection *connection,
    const gchar *sender,
    const gchar *object_path,
    const gchar *interface_name,
    const gchar *method_name,
    GVariant *parameters,
    GDBusMethodInvocation *invocation,
    gpointer user_data
)
{
    const gchar *service;

    if (g_strcmp0 (method_name, "RegisterStatusNotifierItem") == 0)
    {
        StatusNotifierItem *item;
        PropertiesRequest *request;
        gchar *item_name;

        g_variant_get (parameters, "(&s)", &service);

        item = status_notifier_item_new (sender, service);

        g_message (
            "Registered item: service=%s, path=%s",
            item->service,
            item->object_path
        );

        g_ptr_array_add (registered_items, item);

        request = g_new0 (PropertiesRequest, 1);
        request->service = g_strdup (item->service);
        request->object_path = g_strdup (item->object_path);

        g_dbus_connection_call (
            bus_connection,
            item->service,
            item->object_path,
            "org.freedesktop.DBus.Properties",
            "GetAll",
            g_variant_new (
                "(s)",
                "org.kde.StatusNotifierItem"
            ),
            G_VARIANT_TYPE ("(a{sv})"),
            G_DBUS_CALL_FLAGS_NONE,
            -1,
            NULL,
            status_notifier_item_properties_received,
            request
        );

        item_name = g_strconcat (
            item->service,
            item->object_path,
            NULL
        );

        g_dbus_connection_emit_signal (
            bus_connection,
            NULL,
            "/StatusNotifierWatcher",
            "org.kde.StatusNotifierWatcher",
            "StatusNotifierItemRegistered",
            g_variant_new ("(s)", item_name),
            NULL
        );

        g_free (item_name);

        g_dbus_method_invocation_return_value (
            invocation,
            NULL
        );
    }
    else if (g_strcmp0 (method_name, "RegisterStatusNotifierHost") == 0)
    {
        g_variant_get (parameters, "(&s)", &service);

        host_registered = TRUE;

        g_dbus_connection_emit_signal (
            bus_connection,
            NULL,
            "/StatusNotifierWatcher",
            "org.kde.StatusNotifierWatcher",
            "StatusNotifierHostRegistered",
            NULL,
            NULL
        );

        g_dbus_method_invocation_return_value (
            invocation,
            NULL
        );

        g_debug ("Registered tray host: %s", service);
    }
}


static GVariant *
handle_get_property (
    GDBusConnection *connection,
    const gchar *sender,
    const gchar *object_path,
    const gchar *interface_name,
    const gchar *property_name,
    GError **error,
    gpointer user_data
)
{
    if (g_strcmp0 (property_name, "RegisteredStatusNotifierItems") == 0)
    {
        GPtrArray *item_names;
        GVariant *result;

        item_names = g_ptr_array_new_with_free_func (g_free);

        for (guint i = 0; i < registered_items->len; i++)
        {
            StatusNotifierItem *item;
            gchar *item_name;

            item = g_ptr_array_index (registered_items, i);

            item_name = g_strconcat (
                item->service,
                item->object_path,
                NULL
            );

            g_ptr_array_add (item_names, item_name);
        }

        result = g_variant_new_strv (
            (const gchar * const *) item_names->pdata,
            item_names->len
        );

        g_ptr_array_unref (item_names);

        return result;
    }

    if (g_strcmp0 (property_name, "IsStatusNotifierHostRegistered") == 0)
        return g_variant_new_boolean (host_registered);

    if (g_strcmp0 (property_name, "ProtocolVersion") == 0)
        return g_variant_new_int32 (0);

    g_set_error (
        error,
        G_IO_ERROR,
        G_IO_ERROR_INVALID_ARGUMENT,
        "Unknown property: %s",
        property_name
    );

    return NULL;
}


static const GDBusInterfaceVTable interface_vtable = {
    .method_call = handle_method_call,
    .get_property = handle_get_property,
    .set_property = NULL
};


gboolean
status_notifier_watcher_start (GError **error)
{
    GDBusInterfaceInfo *interface_info;
    GVariant *reply;
    guint request_result;
    gboolean success = FALSE;

    registered_items = g_ptr_array_new_with_free_func (
        (GDestroyNotify) status_notifier_item_free
    );

    bus_connection = g_bus_get_sync (
        G_BUS_TYPE_SESSION,
        NULL,
        error
    );

    if (bus_connection == NULL)
        goto out;

    introspection_data = g_dbus_node_info_new_for_xml (
        introspection_xml,
        error
    );

    if (introspection_data == NULL)
        goto out;

    interface_info = g_dbus_node_info_lookup_interface (
        introspection_data,
        "org.kde.StatusNotifierWatcher"
    );

    registration_id = g_dbus_connection_register_object (
        bus_connection,
        "/StatusNotifierWatcher",
        interface_info,
        &interface_vtable,
        NULL,
        NULL,
        error
    );

    if (registration_id == 0)
        goto out;

    reply = g_dbus_connection_call_sync (
        bus_connection,
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus",
        "RequestName",
        g_variant_new (
            "(su)",
            "org.kde.StatusNotifierWatcher",
            4u
        ),
        G_VARIANT_TYPE ("(u)"),
        G_DBUS_CALL_FLAGS_NONE,
        -1,
        NULL,
        error
    );

    if (reply == NULL)
        goto out;

    g_variant_get (reply, "(u)", &request_result);
    g_variant_unref (reply);

    if (request_result != 1 && request_result != 4)
    {
        g_set_error_literal (
            error,
            G_IO_ERROR,
            G_IO_ERROR_EXISTS,
            "Another application already owns org.kde.StatusNotifierWatcher"
        );

        goto out;
    }

    name_owned = TRUE;

    name_owner_changed_subscription_id =
        g_dbus_connection_signal_subscribe (
            bus_connection,
            "org.freedesktop.DBus",
            "org.freedesktop.DBus",
            "NameOwnerChanged",
            "/org/freedesktop/DBus",
            NULL,
            G_DBUS_SIGNAL_FLAGS_NONE,
            name_owner_changed,
            NULL,
            NULL
        );

    /*
     * Tray Apps is also the StatusNotifierHost.
     * Register that state and announce the host.
     */
    host_registered = TRUE;

    g_dbus_connection_emit_signal (
        bus_connection,
        NULL,
        "/StatusNotifierWatcher",
        "org.kde.StatusNotifierWatcher",
        "StatusNotifierHostRegistered",
        NULL,
        NULL
    );

    g_debug ("StatusNotifierWatcher successfully started");
    g_debug ("StatusNotifierHost registered");

    success = TRUE;

out:
    if (!success)
        status_notifier_watcher_stop ();

    return success;
}


void
status_notifier_watcher_stop (void)
{
    if (name_owner_changed_subscription_id != 0 &&
        bus_connection != NULL)
    {
        g_dbus_connection_signal_unsubscribe (
            bus_connection,
            name_owner_changed_subscription_id
        );

        name_owner_changed_subscription_id = 0;
    }

    if (host_registered && bus_connection != NULL)
    {
        g_dbus_connection_emit_signal (
            bus_connection,
            NULL,
            "/StatusNotifierWatcher",
            "org.kde.StatusNotifierWatcher",
            "StatusNotifierHostUnregistered",
            NULL,
            NULL
        );

        host_registered = FALSE;
    }

    if (name_owned && bus_connection != NULL)
    {
        GVariant *reply;

        reply = g_dbus_connection_call_sync (
            bus_connection,
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "ReleaseName",
            g_variant_new (
                "(s)",
                "org.kde.StatusNotifierWatcher"
            ),
            G_VARIANT_TYPE ("(u)"),
            G_DBUS_CALL_FLAGS_NONE,
            -1,
            NULL,
            NULL
        );

        g_clear_pointer (&reply, g_variant_unref);

        name_owned = FALSE;
    }

    if (registration_id != 0 && bus_connection != NULL)
    {
        g_dbus_connection_unregister_object (
            bus_connection,
            registration_id
        );

        registration_id = 0;
    }

    g_clear_pointer (&introspection_data, g_dbus_node_info_unref);
    g_clear_object (&bus_connection);
    g_clear_pointer (&registered_items, g_ptr_array_unref);

    host_registered = FALSE;
}


GPtrArray *
status_notifier_watcher_get_items (void)
{
    GPtrArray *items;

    items = g_ptr_array_new_with_free_func (
        (GDestroyNotify) status_notifier_item_free
    );

    if (registered_items == NULL)
        return items;

    for (guint i = 0; i < registered_items->len; i++)
    {
        StatusNotifierItem *original;
        StatusNotifierItem *copy;

        original = g_ptr_array_index (registered_items, i);

        copy = g_new0 (StatusNotifierItem, 1);

        copy->service = g_strdup (original->service);
        copy->object_path = g_strdup (original->object_path);
        copy->display_name = g_strdup (original->display_name);
        copy->id = g_strdup (original->id);
        copy->icon_name = g_strdup (original->icon_name);
        copy->icon_theme_path = g_strdup (original->icon_theme_path);

        copy->icon_pixmap = original->icon_pixmap != NULL
            ? g_variant_ref (original->icon_pixmap)
            : NULL;

        copy->menu_path = g_strdup (original->menu_path);
        copy->item_is_menu = original->item_is_menu;

        g_ptr_array_add (items, copy);
    }

    return items;
}
