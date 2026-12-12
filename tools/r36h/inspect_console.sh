#!/bin/sh
# Read-only inventory for a USBdiag turn. Never launch the game here.
set -eu
uname -mrv
mountpoint -q /roms || { printf '%s\n' '/roms unavailable'; exit 1; }
df -h /roms
printf '\nActive DRM state\n'
for state in /sys/kernel/debug/dri/*/state; do
    [ -r "$state" ] || continue
    awk '/^crtc\[|^connector\[|^[[:space:]]*(active=|enable=|crtc=|mode:)/' "$state"
done
printf '\nAdvertised connector modes\n'
for modes in /sys/class/drm/card*-*/modes; do
    [ -s "$modes" ] || continue
    printf '%s\n' "$modes"
    cat "$modes"
done
printf '\nInstalled port fingerprints\n'
for file in '/roms/ports/Grand Theft Auto 3.sh' /roms/ports/gta3/re3 \
    /roms/ports/gta3/re3_gl /roms/ports/gta3/re3.ini \
    /roms/ports-datos/gta3/re3 /roms/ports-datos/gta3/re3_gl \
    /roms/ports-datos/gta3/re3.ini; do
    if [ -f "$file" ]; then
        sha256sum "$file"
    else
        printf 'missing: %s\n' "$file"
    fi
done

printf '\nVideo inspection utilities\n'
for name in modetest glxinfo; do
    command -v "$name" || true
done

if command -v modetest >/dev/null 2>&1; then
    printf '\nPanel modes from DRM\n'
    modetest -M rockchip -c 2>/dev/null | awk '/connected|640x480/ {print}'
fi
