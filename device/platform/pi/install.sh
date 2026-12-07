#!/bin/sh
# Builds the panel on a Raspberry Pi and sets it to start at boot.
#
#   cd device && sudo platform/pi/install.sh
#
# Run it again after `git pull` to update. It does not touch any other
# program that starts at boot; see the README for turning those off.
set -eu

if [ "$(id -u)" -ne 0 ]; then
    echo "Run this with sudo." >&2
    exit 1
fi
RUN_AS="${SUDO_USER:-}"
if [ -z "$RUN_AS" ] || [ "$RUN_AS" = "root" ]; then
    echo "Run this with sudo from your own account, not as root." >&2
    exit 1
fi
DEVICE_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD_DIR="$DEVICE_DIR/build-pi"
ENV_FILE=/etc/lvgl-panel.env

echo "== Installing build tools and libraries"
apt-get update
apt-get install -y cmake ninja-build pkg-config git gcc libsdl2-dev libmosquitto-dev \
    libcurl4-openssl-dev

echo "== Building (the first build downloads LVGL and takes several minutes)"
sudo -u "$RUN_AS" cmake -S "$DEVICE_DIR" -B "$BUILD_DIR" -G Ninja -DPANEL_BUILD_HEADLESS=OFF
sudo -u "$RUN_AS" cmake --build "$BUILD_DIR"
install -m 755 "$BUILD_DIR/panel_sim" /usr/local/bin/lvgl-panel

if [ ! -f "$ENV_FILE" ]; then
    echo "== Writing $ENV_FILE"
    # A stable ID from this Pi's machine ID.
    PANEL_ID="pi-$(cut -c1-6 /etc/machine-id)"
    umask 077
    cat > "$ENV_FILE" <<SETTINGS
# Settings for the LVGL panel. Restart after a change:
#   sudo systemctl restart lvgl-panel

# The MQTT broker Home Assistant uses, and a user allowed to connect to it.
PANEL_HOST=homeassistant.local
PANEL_PORT=1883
PANEL_USER=
PANEL_PASSWORD=

# This panel's ID, as it appears in Home Assistant. Do not change it later:
# Home Assistant would see a new panel.
PANEL_PANEL_ID=$PANEL_ID
PANEL_HARDWARE=raspberry-pi

# Must match the base topic chosen in the LVGL Panels integration.
PANEL_BASE_TOPIC=lvgl

PANEL_FULLSCREEN=1
# Read touch straight from the touchscreen. "auto" finds it; or name the
# device, for example /dev/input/event0.
PANEL_TOUCH=auto
# 180 if the screen is mounted upside down; touch is turned to match.
PANEL_ROTATE=0
# "auto" uses the first backlight the Pi lists under /sys/class/backlight.
PANEL_BACKLIGHT=auto
SETTINGS
    umask 022
    NEW_SETTINGS=1
else
    echo "== Keeping the existing $ENV_FILE"
    NEW_SETTINGS=0
fi

echo "== Letting the video group set the backlight"
cat > /etc/udev/rules.d/90-lvgl-panel-backlight.rules <<'RULE'
SUBSYSTEM=="backlight", ACTION=="add", RUN+="/bin/chgrp video /sys/class/backlight/%k/brightness /sys/class/backlight/%k/bl_power", RUN+="/bin/chmod g+w /sys/class/backlight/%k/brightness /sys/class/backlight/%k/bl_power"
RULE
udevadm control --reload
udevadm trigger --subsystem-match=backlight --action=add || true

echo "== Installing the service"
sed "s/@USER@/$RUN_AS/" "$DEVICE_DIR/platform/pi/lvgl-panel.service" \
    > /etc/systemd/system/lvgl-panel.service
systemctl daemon-reload
systemctl enable lvgl-panel.service

echo
if [ "$NEW_SETTINGS" -eq 1 ]; then
    echo "Installed. Next:"
    echo "  1. sudo nano $ENV_FILE     (set the broker address, user and password)"
    echo "  2. Turn off whatever else starts on the screen at boot (see the README)"
    echo "  3. sudo reboot"
else
    systemctl restart lvgl-panel.service || true
    echo "Updated and restarted. Follow it with: journalctl -u lvgl-panel -f"
fi
