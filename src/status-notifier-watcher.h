#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct
{
    gchar *service;
    gchar *object_path;
    gchar *display_name;
    gchar *id;
    gchar *icon_name;
    gchar *icon_theme_path;
    GVariant *icon_pixmap;
    gchar *menu_path;
    gboolean item_is_menu;
} StatusNotifierItem;

typedef void (*StatusNotifierWatcherItemsChangedFunc) (
    gpointer user_data
);

void status_notifier_watcher_set_items_changed_callback (
    StatusNotifierWatcherItemsChangedFunc callback,
    gpointer user_data
);

void status_notifier_item_free (StatusNotifierItem *item);

GPtrArray *status_notifier_watcher_get_items (void);
gboolean status_notifier_watcher_start (GError **error);
void status_notifier_watcher_stop (void);

G_END_DECLS
