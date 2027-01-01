#!/usr/bin/env bash
set -euo pipefail

# TrayApps Flatpak bundle builder

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

MANIFEST="$PROJECT_DIR/io.github.pantelismn.TrayApps.json"
BUILD_DIR="$HOME/Projects/.trayapps-flatpak-build"
REPO="$HOME/Projects/.trayapps-flatpak-repo"
BUNDLE="$PROJECT_DIR/TrayApps.flatpak"

APP_ID="io.github.pantelismn.TrayApps"
BRANCH="master"

RUNTIME_REPO="https://dl.flathub.org/repo/flathub.flatpakrepo"

echo "==> Checking dependencies..."

command -v flatpak-builder >/dev/null
command -v flatpak >/dev/null

if [[ ! -f "$MANIFEST" ]]; then
    echo "Error: Flatpak manifest not found."
    exit 1
fi

echo "==> Cleaning previous build..."

rm -rf "$BUILD_DIR" "$REPO"

echo "==> Building TrayApps..."

flatpak-builder \
    --force-clean \
    --repo="$REPO" \
    --default-branch="$BRANCH" \
    "$BUILD_DIR" \
    "$MANIFEST"

echo "==> Creating Flatpak bundle..."

flatpak build-bundle \
    "$REPO" \
    "$BUNDLE" \
    "$APP_ID" \
    "$BRANCH" \
    --runtime-repo="$RUNTIME_REPO"

echo
echo "Successfully created:"
echo "$BUNDLE"