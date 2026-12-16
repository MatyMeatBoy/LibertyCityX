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
base_game=$roms_dir/ports-datos/gta3
game_dir=$base_game
engine=$app_dir/re3
shaders=$app_dir/vulkan-shaders
drm=/usr/local/bin/drm-refresh
control=

if [[ -n "${RE3_ASSET_VIEW:-}" ]]; then
    game_dir=$RE3_ASSET_VIEW
elif [[ "${1:-}" != --gestor-de-mods && -r "$app_dir/mod_manager.py" && -s "$game_dir/.gta3-mods/active.json" ]]; then
    exec python3 "$app_dir/mod_manager.py" --base "$game_dir" launch "$0" "$@"
fi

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
panel_dir=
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
                panel_dir=
                status=1
            fi
        fi
    fi
    if [[ -n "$panel_state" ]]; then
        rm -f -- "$panel_state"
    fi
    if [[ -n "$panel_dir" ]]; then
        rmdir -- "$panel_dir"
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

if [[ "${1:-}" == --gestor-de-mods ]]; then
    if [[ ! -t 0 ]]; then
        terminal=$(cat /sys/class/tty/tty0/active 2>/dev/null)
        if [[ ! "$terminal" =~ ^tty[0-9]+$ || ! -w "/dev/$terminal" ]]; then
            printf 'No se pudo abrir la consola del gestor de mods.\n' >&2
            exit 1
        fi
        exec <"/dev/$terminal" >"/dev/$terminal" 2>&1
        export TERM=linux
    fi
    export SDL_GAMECONTROLLERCONFIG="${sdl_controllerconfig:-}"
    if [[ -n "${GPTOKEYB:-}" ]] && command -v dialog >/dev/null; then
        "$GPTOKEYB" "dialog" -c "$app_dir/mod_manager.gptk" &
        mapper_pid=$!
    fi
    python3 "$app_dir/mod_manager.py" --base "$base_game" menu
    exit $?
fi

if [[ ! -x "$engine" || ! -r "$shaders/im2d.vert.spv" || ! -r "$shaders/im2d.frag.spv" ]]; then
    printf '%s\n' 'The GTA III Vulkan build or its shaders are missing.' >&2
    exit 1
fi
if [[ ! -r "$game_dir/models/gta3.img" || ! -r "$game_dir/data/gta3.dat" ]]; then
    printf 'Original GTA III data is required in %s\n' "$game_dir" >&2
    exit 1
fi

export RE3_VK_PANEL_77=0
if [[ -x "$drm" ]]; then
    panel_dir=$(mktemp -d "${TMPDIR:-/tmp}/gta3-panel.XXXXXX") || exit 1
    panel_state=$panel_dir/estado
    "${elevated[@]}" "$drm" set 59.935683 "$panel_state" || [[ -s "$panel_state" ]] || exit 1
fi

cd -- "$game_dir" || exit 1
export SDL_VIDEODRIVER=kmsdrm SDL_GAMECONTROLLERCONFIG="${sdl_controllerconfig:-}"
export RE3_NATIVE_VULKAN_GAME=1 RE3_VK_SDL_SURFACE=0 RE3_VK_SHADER_DIR="$shaders"
export RE3_PORTMASTER_DEFAULT_LANGUAGE=es
export RE3_VK_FRAMES_IN_FLIGHT="${RE3_VK_FRAMES_IN_FLIGHT:-2}"
export RE3_VK_WORLD_PIPELINES="${RE3_VK_WORLD_PIPELINES:-$app_dir/vulkan-pipelines.txt}"
export LD_LIBRARY_PATH="$app_dir/libs:$base_game/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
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
