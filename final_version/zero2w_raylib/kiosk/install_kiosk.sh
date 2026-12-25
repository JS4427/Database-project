#!/usr/bin/env bash
set -euo pipefail

# One-command auto-boot kiosk installer for Raspberry Pi Zero 2 W
# Usage:
#   ./kiosk/install_kiosk.sh --desktop   # Raspberry Pi OS with Desktop (Wayland / X11)
#   ./kiosk/install_kiosk.sh --drm       # Raspberry Pi OS Lite headless KMS/DRM (fastest boot)

MODE="${1:-}"
if [[ "$MODE" != "--desktop" && "$MODE" != "--drm" ]]; then
    echo "Usage: $0 [--desktop | --drm]"
    echo "  --desktop  Auto-launch fullscreen on Raspberry Pi OS Desktop auto-login"
    echo "  --drm      Boot straight into fullscreen KMS/DRM systemd service (Pi OS Lite)"
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
if [[ -f "$APP_DIR/database.db" ]]; then
    DB_PATH="$APP_DIR/database.db"
else
    DB_PATH="$(cd "$APP_DIR/.." && pwd)/database.db"
fi
BIN_PATH="$APP_DIR/storage_3d_raylib"
TARGET_USER="${SUDO_USER:-$USER}"
TARGET_HOME="$(eval echo "~$TARGET_USER")"

if [[ ! -x "$BIN_PATH" ]]; then
    echo "Error: $BIN_PATH not found or not executable."
    if [[ "$MODE" == "--drm" ]]; then
        echo "Build it first with: cd \"$APP_DIR\" && make pi-drm"
    else
        echo "Build it first with: cd \"$APP_DIR\" && make"
    fi
    exit 1
fi

echo "==> Configuring Pi Zero 2 W for user '$TARGET_USER'"
echo "    App dir : $APP_DIR"
echo "    Database: $DB_PATH"

# 1. Enable SPI0 (/dev/spidev0.0 on GPIO 10) for the 45 WS2812B LEDs
if command -v raspi-config >/dev/null 2>&1; then
    echo "==> Enabling SPI interface and disabling screen blanking..."
    sudo raspi-config nonint do_spi 0
    sudo raspi-config nonint do_blanking 1 || true
fi

# 2. Ensure user has permissions for SPI LEDs, DRM display, and capacitive touch input
echo "==> Adding $TARGET_USER to spi, video, input, render groups..."
sudo usermod -aG spi,video,input,render "$TARGET_USER"

if [[ "$MODE" == "--drm" ]]; then
    echo "==> Installing headless KMS/DRM systemd kiosk service..."
    TMP_UNIT="$(mktemp)"
    sed -e "s|__USER__|$TARGET_USER|g" \
        -e "s|__APP_DIR__|$APP_DIR|g" \
        -e "s|__DB_PATH__|$DB_PATH|g" \
        "$SCRIPT_DIR/storage-3d.service" > "$TMP_UNIT"

    sudo install -m 0644 "$TMP_UNIT" /etc/systemd/system/storage-3d.service
    rm -f "$TMP_UNIT"

    sudo systemctl daemon-reload
    sudo systemctl enable storage-3d.service

    if command -v raspi-config >/dev/null 2>&1; then
        # Boot to CLI (multi-user.target) so DRM owns the display without X11/Wayland
        sudo raspi-config nonint do_boot_behaviour B1 || true
    fi

    echo ""
    echo "Done! Headless DRM kiosk installed."
    echo "  Reboot to test auto-boot : sudo reboot"
    echo "  View logs over SSH       : journalctl -u storage-3d.service -f"
    echo "  Stop / disable kiosk     : sudo systemctl stop storage-3d.service"
else
    echo "==> Installing Desktop auto-login + fullscreen autostart entry..."
    if command -v raspi-config >/dev/null 2>&1; then
        # B4 = Desktop auto-login
        sudo raspi-config nonint do_boot_behaviour B4 || true
    fi

    AUTOSTART_DIR="$TARGET_HOME/.config/autostart"
    mkdir -p "$AUTOSTART_DIR"
    sed -e "s|__APP_DIR__|$APP_DIR|g" \
        -e "s|__DB_PATH__|$DB_PATH|g" \
        "$SCRIPT_DIR/storage-3d-desktop.desktop" > "$AUTOSTART_DIR/storage-3d.desktop"

    echo ""
    echo "Done! Desktop kiosk autostart installed at $AUTOSTART_DIR/storage-3d.desktop."
    echo "  Reboot to test auto-boot : sudo reboot"
    echo "  Disable autostart        : rm \"$AUTOSTART_DIR/storage-3d.desktop\""
fi
