#!/bin/sh
# Run the supplied executable with its original INI in an isolated profile.
# The run writes telemetry to a fresh caller-owned results directory.
set -eu

if [ "$#" -ne 3 ]; then
    printf 'Usage: %s GAME_DIR PROBE_DIR RESULT_DIR\n' "$0" >&2
    exit 2
fi

game=$(realpath -e "$1")
probes=$(realpath -e "$2")
result=$(realpath -m "$3")
for file in re3 re3_gl re3.ini models/gta3.img data/gta3.dat; do
    [ -r "$game/$file" ] || { printf 'Missing game input: %s\n' "$file" >&2; exit 1; }
done
for name in swap_trace.so gl_trace.so; do
    [ -r "$probes/$name" ] || { printf 'Missing probe: %s\n' "$name" >&2; exit 1; }
done
case "$result/" in
    "$game/"*|"$probes/"*)
        printf '%s\n' 'Choose a results path outside the source game and probe directories.' >&2
        exit 2
        ;;
esac

mkdir "$result"
profile=$(mktemp -d "${TMPDIR:-/tmp}/gta3-reference.XXXXXX")
display_watch=
cleanup()
{
    if [ -n "$display_watch" ]; then
        kill "$display_watch" 2>/dev/null || true
        wait "$display_watch" 2>/dev/null || true
    fi
    # Only the freshly created profile is removed. Symlink targets remain on TF1.
    rm -rf -- "$profile"
}
trap cleanup EXIT
mkdir "$profile/game" "$profile/home"

# Build the link tree on a Linux filesystem. Fields written by the game
# are absent or real files in this profile, never links to the source.
for dir in anim audio data libs models movies neo skins TEXT txd; do
    if [ -d "$game/$dir" ]; then
        cp -as "$game/$dir" "$profile/game/"
    fi
done
for generated in audio/sound.cache data/caps.dat models/txd.img models/txd.dir; do
    parent=$profile/game/${generated%/*}
    if [ -d "$parent" ]; then
        link=$(find "$parent" -maxdepth 1 -type l -iname "${generated##*/}" -print -quit)
        if [ -n "$link" ]; then
            # RenderWare may replace the supplied texture image and index as a pair.
            copy=$(mktemp "$parent/.re3-copy.XXXXXX")
            cp -L -- "$link" "$copy"
            mv -f -- "$copy" "$link"
        fi
    fi
done
mkdir "$profile/game/userfiles" "$profile/game/mp3"
cp "$game/re3.ini" "$profile/game/re3.ini"
cd "$profile/game"

# Match the decision in the supplied PortMaster launcher.
if command -v glxinfo >/dev/null 2>&1 && glxinfo 2>/dev/null | grep -q 'OpenGL version string'; then
    exe=re3_gl
    libdir=$game
    if [ -r /sys/class/input/js0/device/name ]; then
        name=$(cat /sys/class/input/js0/device/name)
        awk -v joystick="$name" '
            /^[[:space:]]*JoystickName[[:space:]]*=/ { print "JoystickName = " joystick; next }
            { print }
        ' re3.ini > re3.with-joystick.ini
        mv re3.with-joystick.ini re3.ini
    fi
else
    exe=re3
    libdir=$game/libs
fi
engine=$game/$exe
if [ -n "${RE3_DIAGNOSTIC_BINARY:-}" ]; then
    engine=$(realpath -e "$RE3_DIAGNOSTIC_BINARY")
    [ -f "$engine" ] && [ -x "$engine" ]
fi
sha256sum "$engine" "$game/re3.ini" > "$result/inputs.sha256"
printf 'binary=%s\n' "$exe" > "$result/backend.txt"

preload="$probes/swap_trace.so:$probes/gl_trace.so"
if [ -n "${RE3_GPU_TRACE:-}" ]; then
    if [ "$exe" != re3 ] || [ ! -r "$probes/gpu_trace.so" ]; then
        printf '%s\n' 'The GPU timer requires the SDL2 build and gpu_trace.so.' >&2
        exit 1
    fi
    preload="$preload:$probes/gpu_trace.so"
fi
capture_path=
if [ "${RE3_REFERENCE_ROUTE:-}" = drive ]; then
    if [ "$exe" != re3 ] || [ ! -r "$probes/portland_start.so" ]; then
        printf '%s\n' 'The recorded driving input requires the SDL2 build and portland_start.so.' >&2
        exit 1
    fi
    preload="$preload:$probes/portland_start.so"
    if [ "${RE3_REFERENCE_CAPTURE:-}" = 1 ]; then
        capture_path="$result/route.ppm"
        printf 'capture=enabled\n' >> "$result/backend.txt"
    fi
fi

snapshot_display()
{
    # USBdiag runs the game as the console user, but DRM state may be root-only.
    set -- /sys/kernel/debug/dri/*/state
    if [ -r "$1" ]; then
        cat "$@"
    else
        sudo -n sh -c 'cat /sys/kernel/debug/dri/*/state'
    fi 2>/dev/null | awk '/^crtc\[|^connector\[|^[[:space:]]*(active=|enable=|crtc=|mode:)/'
    dmesg 2>/dev/null | awk '/Update mode to / { last = $0 } END { if (last != "") print last }'
}

snapshot_display > "$result/panel-before.txt"
(sleep 23; snapshot_display) > "$result/panel-during.txt" &
display_watch=$!
env HOME="$profile/home" XDG_DATA_HOME="$profile/home" XDG_CONFIG_HOME="$profile/home" \
    LD_LIBRARY_PATH="$libdir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$preload" \
    RE3_SWAP_TRACE="$result/swap.csv" RE3_GL_TRACE="$result/gl.csv" RE3_PORTLAND_DRIVE=1 \
    RE3_CAPTURE_PATH="$capture_path" \
    timeout -k 3s 65s "$engine" > "$result/game.log" 2>&1

# A normal close flushes both probes.
grep '^# samples=' "$result/swap.csv"
head -n 3 "$result/gl.csv"
