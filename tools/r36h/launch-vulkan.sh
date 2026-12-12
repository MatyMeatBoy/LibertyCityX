#!/bin/bash
# Install as /roms/ports/Grand Theft Auto 3.sh with the Vulkan build in ports/gta3.
set -o pipefail

ports_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1
roms_dir=${ports_dir%/*}
if ! mountpoint -q "$roms_dir"; then
    printf 'Game storage is not mounted at %s\n' "$roms_dir" >&2
    exit 1
fi
app_dir=$ports_dir/gta3
game_dir=$roms_dir/ports-datos/gta3
engine=$app_dir/re3
shaders=$app_dir/vulkan-shaders
drm=/usr/local/bin/drm-refresh
control=

for candidate in /opt/system/Tools/PortMaster /opt/tools/PortMaster \
    "${XDG_DATA_HOME:-$HOME/.local/share}/PortMaster" "$ports_dir/PortMaster"; do
    if [[ -r "$candidate/control.txt" ]]; then
        control=$candidate/control.txt
        break
    fi
done
if [[ -z "$control" ]]; then
    printf '%s\n' 'PortMaster control.txt is required.' >&2
    exit 1
fi
source "$control"
get_controls
read -r -a elevated <<< "${ESUDO:-}"

mapper_pid=
game_pid=
panel_state=
cleanup() {
    local status=$?
    trap - EXIT
    if [[ -n "$mapper_pid" ]]; then
        kill "$mapper_pid" 2>/dev/null || true
        wait "$mapper_pid" 2>/dev/null || true
    fi
    if [[ -s "$panel_state" ]]; then
        if [[ $(cat /sys/class/graphics/fb0/name 2>/dev/null) == rockchipdrmfb ]]; then
            "${elevated[@]}" python3 -c 'import fcntl,os; fd=os.open("/dev/fb0",os.O_RDWR); fcntl.ioctl(fd,0x4611,0)' || true
        fi
        if ! "${elevated[@]}" "$drm" restore "$panel_state"; then
            if [[ $(cat /sys/class/graphics/fb0/name 2>/dev/null) == rockchipdrmfb ]]; then
                "${elevated[@]}" python3 -c 'import fcntl,os; fd=os.open("/dev/fb0",os.O_RDWR); fcntl.ioctl(fd,0x4611,4); fcntl.ioctl(fd,0x4611,0)' || true
            fi
            if ! "${elevated[@]}" "$drm" restore "$panel_state"; then
                printf 'Could not restore panel mode. Saved state at %s\n' "$panel_state" >&2
                panel_state=
                status=1
            fi
        fi
    fi
    if [[ -n "$panel_state" ]]; then
        rm -f -- "$panel_state"
    fi
    if declare -F pm_finish >/dev/null; then
        pm_finish
    fi
    exit "$status"
}
stop_game() {
    if [[ -n "$game_pid" ]]; then
        kill -TERM "$game_pid" 2>/dev/null || true
        wait "$game_pid" 2>/dev/null || true
    fi
    exit "$1"
}
trap cleanup EXIT
trap 'stop_game 130' INT
trap 'stop_game 143' TERM HUP

if [[ ! -x "$engine" || ! -r "$shaders/im2d.vert.spv" || ! -r "$shaders/im2d.frag.spv" ]]; then
    printf '%s\n' 'The GTA III Vulkan build or its shaders are missing.' >&2
    exit 1
fi
if [[ ! -r "$game_dir/models/gta3.img" || ! -r "$game_dir/data/gta3.dat" ]]; then
    printf 'Original GTA III data is required in %s\n' "$game_dir" >&2
    exit 1
fi

if [[ -x "$drm" ]]; then
    panel_state=$(mktemp "${TMPDIR:-/tmp}/gta3-panel.XXXXXX") || exit 1
    "${elevated[@]}" "$drm" set 59.935683 "$panel_state" || [[ -s "$panel_state" ]] || exit 1
fi

cd -- "$game_dir" || exit 1
export SDL_VIDEODRIVER=kmsdrm SDL_GAMECONTROLLERCONFIG="${sdl_controllerconfig:-}"
export RE3_NATIVE_VULKAN_GAME=1 RE3_VK_SDL_SURFACE=0 RE3_VK_SHADER_DIR="$shaders"
export RE3_VK_WORLD_PIPELINES="${RE3_VK_WORLD_PIPELINES:-$app_dir/vulkan-pipelines.txt}"
export LD_LIBRARY_PATH="$app_dir/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
if [[ -r /usr/share/vulkan/icd.d/mali.json ]]; then
    export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/mali.json
fi
if [[ -n "${GPTOKEYB:-}" ]]; then
    "$GPTOKEYB" "${engine##*/}" &
    mapper_pid=$!
fi
"$engine" &
game_pid=$!
wait "$game_pid"
