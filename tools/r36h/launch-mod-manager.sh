#!/bin/bash
# Install as /roms/ports/GTA III - Gestor de mods.sh.
ports_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1
exec bash "$ports_dir/Grand Theft Auto 3.sh" --gestor-de-mods
