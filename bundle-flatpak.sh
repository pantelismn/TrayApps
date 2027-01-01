#!/usr/bin/env bash
set -euo pipefail

# TrayApps Flatpak bundle builder

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

STAGING="$HOME/Projects/.gnome-builder/projects/TrayApps/flatpak/staging/x86_64-main"
REPO="/tmp/trayapps-export-repo"
BUNDLE="$PROJECT_DIR/TrayApps.flatpak"

APP_ID="io.github.pantelismn.TrayApps"
BRANCH="master"

echo "==> Checking staging directory..."

if [[ ! -d "$STAGING/files" ]]; then
    echo "Error: GNOME Builder staging directory not found."
    exit 1
fi

echo "==> Generating Flatpak exports and restoring permissions..."

rm -rf "$STAGING/export"

flatpak build-finish \
    --verbose \
    --command=trayapps \
    --share=network \
    --share=ipc \
    --socket=fallback-x11 \
    --socket=wayland \
    --socket=session-bus \
    --device=dri \
    --filesystem=home:ro \
    --own-name=org.kde.StatusNotifierWatcher \
    --talk-name=org.freedesktop.DBus \
    "$STAGING"

echo "==> Exporting build..."

flatpak build-export "$REPO" "$STAGING" "$BRANCH"

echo "==> Creating bundle..."

flatpak build-bundle \
    "$REPO" \
    "$BUNDLE" \
    "$APP_ID" \
    "$BRANCH"

echo
echo "Successfully created:"
echo "$BUNDLE"

