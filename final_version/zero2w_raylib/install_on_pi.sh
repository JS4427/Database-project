#!/usr/bin/env bash
set -euo pipefail

# All-in-one Raspberry Pi Zero 2 W builder, static bundler & kiosk installer.
# Builds static libraylib.a for the Pi's ARM CPU, links it directly into a
# single standalone executable inside ./dist/, and optionally installs auto-boot.
#
# Usage:
#   ./install_on_pi.sh --desktop     # Pi OS with Desktop (Wayland/X11) + auto-boot
#   ./install_on_pi.sh --drm         # Pi OS Lite headless KMS/DRM (fastest boot)
#   ./install_on_pi.sh --build-only  # Build standalone ./dist/ folder only

MODE="${1:---desktop}"
if [[ "$MODE" != "--desktop" && "$MODE" != "--drm" && "$MODE" != "--build-only" ]]; then
    echo "Usage: $0 [--desktop | --drm | --build-only]"
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

RAYLIB_TAG="5.5"
RAYLIB_DIR="$SCRIPT_DIR/.raylib-src"
DIST_DIR="$SCRIPT_DIR/dist"

echo "==> Installing system build dependencies on Raspberry Pi..."
sudo apt-get update
if [[ "$MODE" == "--drm" ]]; then
    sudo apt-get install -y build-essential git pkg-config \
        libdrm-dev libgbm-dev libegl1-mesa-dev libgles2-mesa-dev
else
    sudo apt-get install -y build-essential git pkg-config \
        libasound2-dev libx11-dev libxrandr-dev libxi-dev libgl1-mesa-dev \
        libglu1-mesa-dev libxcursor-dev libxinerama-dev libwayland-dev libxkbcommon-dev
fi

# 1. Fetch & compile raylib as a static library (libraylib.a) for this Pi's ARM arch
if [[ ! -d "$RAYLIB_DIR/src" ]]; then
    echo "==> Downloading raylib $RAYLIB_TAG source..."
    git clone --depth 1 --branch "$RAYLIB_TAG" https://github.com/raysan5/raylib.git "$RAYLIB_DIR"
fi

echo "==> Building static libraylib.a ($MODE)..."
make -C "$RAYLIB_DIR/src" clean
if [[ "$MODE" == "--drm" ]]; then
    make -C "$RAYLIB_DIR/src" -j"$(nproc)" PLATFORM=PLATFORM_DRM RAYLIB_LIBTYPE=STATIC
else
    make -C "$RAYLIB_DIR/src" -j"$(nproc)" PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC
fi

# 2. Compile single standalone executable with libraylib.a baked inside
mkdir -p "$DIST_DIR"
echo "==> Compiling standalone storage_3d_raylib into $DIST_DIR/..."
if [[ "$MODE" == "--drm" ]]; then
    gcc -O2 -Wall -Wextra -std=c11 \
        -I"$RAYLIB_DIR/src" \
        -o "$DIST_DIR/storage_3d_raylib" \
        main.c storage_core.c led_driver.c \
        "$RAYLIB_DIR/src/libraylib.a" \
        -lGLESv2 -lEGL -ldrm -lgbm -lpthread -lrt -lm -ldl
else
    gcc -O2 -Wall -Wextra -std=c11 \
        -I"$RAYLIB_DIR/src" \
        -o "$DIST_DIR/storage_3d_raylib" \
        main.c storage_core.c led_driver.c \
        "$RAYLIB_DIR/src/libraylib.a" \
        -lGL -lm -lpthread -ldl -lrt -lX11
fi

# 3. Pack all runtime files into ./dist/ (one self-contained folder!)
if [[ -f "$SCRIPT_DIR/database.db" ]]; then
    cp -n "$SCRIPT_DIR/database.db" "$DIST_DIR/database.db" || true
elif [[ -f "$SCRIPT_DIR/../database.db" ]]; then
    cp -n "$SCRIPT_DIR/../database.db" "$DIST_DIR/database.db" || true
fi
cp -r "$SCRIPT_DIR/kiosk" "$DIST_DIR/"
chmod +x "$DIST_DIR/kiosk/install_kiosk.sh"

echo ""
echo "==> Standalone bundle created in: $DIST_DIR"
ls -lh "$DIST_DIR"

if [[ "$MODE" == "--desktop" || "$MODE" == "--drm" ]]; then
    echo ""
    echo "==> Installing auto-boot kiosk ($MODE) and enabling SPI0 (GPIO 10)..."
    "$DIST_DIR/kiosk/install_kiosk.sh" "$MODE"
fi

echo ""
echo "All set! You can now copy '$DIST_DIR' to any other Pi Zero 2 W SD card"
echo "without needing raylib or a compiler installed."
