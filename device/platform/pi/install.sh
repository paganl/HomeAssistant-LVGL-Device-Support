#!/bin/sh
# Builds the panel on a Raspberry Pi and sets it to start at boot.
#
#   cd device && sudo platform/pi/install.sh
#
# After that the panel updates itself: Home Assistant tells it which release
# to fetch, and lvgl-panel-update installs it. Running this again after
# `git pull` installs what is in this folder instead. It does not touch any
# other program that starts at boot; see the README for turning those off.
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
ROOT=/opt/lvgl-panel
STATE=/var/lib/lvgl-panel
VERSION="$(sed -n 's/^#define PANEL_VERSION "\(.*\)"$/\1/p' "$DEVICE_DIR/core/version.h")"
if [ -z "$VERSION" ]; then
    echo "Cannot read the version from core/version.h." >&2
    exit 1
fi
# The build this system takes, for example linux-arm64-bookworm.
OTA_TARGET="linux-$(dpkg --print-architecture)-$(. /etc/os-release && echo "${VERSION_CODENAME:-unknown}")"

echo "== Installing build tools and libraries"
apt-get update
apt-get install -y cmake ninja-build pkg-config git gcc g++ libsdl2-dev libmosquitto-dev \
    libcurl4-openssl-dev curl ca-certificates

echo "== Building (the first build downloads LVGL and takes several minutes)"
sudo -u "$RUN_AS" cmake -S "$DEVICE_DIR" -B "$BUILD_DIR" -G Ninja -DPANEL_BUILD_HEADLESS=OFF
sudo -u "$RUN_AS" cmake --build "$BUILD_DIR"

echo "== Installing version $VERSION"
# Each version has a folder of its own and "current" points at the one in
# use, so the updater can switch, and switch back.
install -d -m 755 "$ROOT/releases/$VERSION"
install -m 755 "$BUILD_DIR/panel_sim" "$ROOT/releases/$VERSION/lvgl-panel"
ln -sfn "releases/$VERSION" "$ROOT/current.new"
mv -fT "$ROOT/current.new" "$ROOT/current"
# Where earlier versions of this script put the program.
rm -f /usr/local/bin/lvgl-panel
# The panel leaves update requests in a folder of its own; the rest is root's.
install -d -m 755 "$STATE"
install -d -m 755 -o "$RUN_AS" "$STATE/panel"
install -m 755 "$DEVICE_DIR/platform/pi/lvgl-panel-update" /usr/local/sbin/lvgl-panel-update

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
sed -e "s/@USER@/$RUN_AS/" -e "s/@OTA@/$OTA_TARGET/" \
    "$DEVICE_DIR/platform/pi/lvgl-panel.service" > /etc/systemd/system/lvgl-panel.service
install -m 644 "$DEVICE_DIR/platform/pi/lvgl-panel-update.path" \
    "$DEVICE_DIR/platform/pi/lvgl-panel-update.service" /etc/systemd/system/
systemctl daemon-reload
systemctl enable lvgl-panel.service
systemctl enable --now lvgl-panel-update.path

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
