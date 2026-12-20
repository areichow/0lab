#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."

wp=.local/owner-tests/wp-5.6b
level=.local/owner-tests/wp-5.6c
fixture="$wp/rev55-dedicated"
mkdir "$fixture"
mkdir -p "$fixture/home" "$fixture/data/0lab/tracks"
cp "$wp"/data/0lab/tracks/LAT*.0tr "$fixture/data/0lab/tracks/"
cp "$level"/data/0lab/tracks/0[12]*.0tr "$fixture/data/0lab/tracks/"
cp "$level/reference.wav" "$fixture/"

cat > "$fixture/home/.0lab.conf" <<'CONFIG'
[application]
dark_mode=yes

[external]
midi_in=yes
usb_audio=yes
audio_sink=alsa:hw:CARD=ES8389Audio,DEV=0
CONFIG

cat > "$fixture/launch.sh" <<'LAUNCH'
#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

if [ "$(id -un)" != rev ]; then
    echo "Launch the dedicated fixture as rev." >&2
    exit 1
fi
if [ -e /tmp/zeroacid-wp56a-amy-running ] || pgrep -x '0lab|zeroacid' >/dev/null; then
    echo "A Zero test or 0lab session is already running." >&2
    exit 1
fi
if [ "$(cat /proc/asound/card1/pcm0p/sub0/status)" != closed ]; then
    echo "The ES8389 PCM is in use. Close the active session before launching." >&2
    exit 1
fi

if systemctl --user is-active --quiet APPLaunch.service; then
    systemctl --user stop APPLaunch.service
    trap 'systemctl --user start APPLaunch.service' EXIT
fi
env ZEROACID_AUDIO_RESIDENCY=1 HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \
    XDG_DATA_HOME="$fixture/data" XDG_CACHE_HOME="$fixture/cache" /usr/bin/0lab "$@"
LAUNCH
chmod 755 "$fixture/launch.sh"
sh -n "$fixture/launch.sh"
(cd "$fixture" && sha256sum launch.sh home/.0lab.conf data/0lab/tracks/*.0tr reference.wav > SHA256SUMS)
