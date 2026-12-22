#!/usr/bin/env python3
"""Select loose-data mods and run GTA III in an isolated game directory."""

import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


ASSET_DIRS = {"anim", "audio", "data", "models", "movies", "mp3", "neo", "skins", "text", "txd"}
PROGRAM_SUFFIXES = {".asi", ".dll", ".exe", ".so", ".sh", ".bat", ".cmd", ".py", ".appimage"}
WRITABLE_CACHE = {"audio/sound.cache", "data/caps.dat", "models/txd.img", "models/txd.dir"}
ARCHIVE_PAIRS = (("models/gta3.img", "models/gta3.dir"), ("models/txd.img", "models/txd.dir"))
MOD_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9 _.-]{0,63}")


def store(path, data):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as output:
        output.write(data)
        staged = Path(output.name)
    try:
        os.replace(staged, path)
    finally:
        staged.unlink(missing_ok=True)


def file_map(folder, mod, aliases=None):
    files = {}
    directories = {}
    for asset in sorted(folder.iterdir()):
        if asset.name.casefold() not in ASSET_DIRS:
            if mod and asset.name.lower() not in {"readme.md", "readme.txt", "license", "license.txt"}:
                raise ValueError(f"Ruta no compatible en {folder.name}: {asset.name}")
            continue
        if asset.is_symlink() or not asset.is_dir():
            raise ValueError(f"Carpeta de datos inválida: {asset}")
        for parent, subdirs, names in os.walk(asset, followlinks=False):
            relative = Path(parent).relative_to(folder)
            if Path(parent).is_symlink() or any((Path(parent) / name).is_symlink() for name in subdirs):
                raise ValueError(f"Enlace no permitido: {parent}")
            key = relative.as_posix().casefold()
            if mod and key in directories:
                raise ValueError(f"Carpetas ambiguas por mayúsculas: {relative}")
            directories[key] = relative
            for name in names:
                source = Path(parent) / name
                if source.is_symlink() or not source.is_file():
                    raise ValueError(f"Archivo no compatible: {source}")
                if mod and source.suffix.casefold() in PROGRAM_SUFFIXES:
                    raise ValueError(f"El gestor admite datos sueltos: {source.name}")
                logical = (relative / name).as_posix().casefold()
                if logical in directories or (mod and logical in files):
                    raise ValueError(f"Ruta ambigua por mayúsculas: {source}")
                entry = (relative / name, source)
                if logical in files:
                    aliases.setdefault(logical, []).append(entry)
                else:
                    files[logical] = entry
    if mod:
        for image, index in ARCHIVE_PAIRS:
            if (image in files) != (index in files):
                raise ValueError(f"{folder.name}: el archivo IMG y su índice DIR deben ir juntos")
        if not files:
            raise ValueError(f"{folder.name}: agrega una carpeta de datos del juego")
    return files


def installed(mods):
    found = {}
    for child in sorted(mods.iterdir()):
        name = child.name
        if child.is_symlink() or not child.is_dir() or not MOD_NAME.fullmatch(name):
            continue
        if name.casefold() in (key.casefold() for key in found):
            raise ValueError(f"Nombre de mod duplicado: {name}")
        found[name] = child
    return found


def read_selection(state):
    if not state.exists():
        return []
    names = json.loads(state.read_text(encoding="utf-8"))
    if not isinstance(names, list) or any(not isinstance(name, str) for name in names) or len(set(names)) != len(names):
        raise ValueError("La selección de mods no es válida")
    return names


def choose(available, active):
    dialog = shutil.which("dialog")
    if not available:
        message = "Coloca cada mod de datos en su propia carpeta dentro de modloader."
        if dialog:
            subprocess.run([dialog, "--title", "Gestor de mods", "--msgbox", message, "9", "64"], check=False)
        else:
            print(message)
        return []
    if not dialog:
        for index, name in enumerate(available, 1):
            mark = "*" if name in active else " "
            print(f"{index:2d}. [{mark}] {name}")
        reply = input("Números separados por espacios, 0 para desactivar todo, Enter para cancelar: ").strip()
        if not reply:
            return active
        if reply == "0":
            return []
        selected = [int(number) for number in reply.split()]
        if any(number < 1 or number > len(available) for number in selected):
            raise ValueError("Número de mod fuera de rango")
        return [list(available)[number - 1] for number in selected]
    entries = [str(value) for name in available for value in (name, "", "on" if name in active else "off")]
    result = subprocess.run(
        [dialog, "--stdout", "--separate-output", "--title", "GTA III · Gestor de mods",
         "--checklist", "A activa o desactiva · START guarda · B cancela", "20", "66", "12", *entries],
        stdout=subprocess.PIPE, text=True, check=False,
    )
    return result.stdout.splitlines() if result.returncode == 0 else active


def overlay(base, available, selected):
    aliases = {}
    files = file_map(base, mod=False, aliases=aliases)
    directories = {}
    for relative, _ in files.values():
        for parent in relative.parents:
            directories[parent.as_posix().casefold()] = parent
    for name in selected:
        for key, (relative, source) in file_map(available[name], mod=True).items():
            if key in files:
                relative = files[key][0]
                if key in aliases:
                    aliases[key] = [(path, source) for path, _ in aliases[key]]
            else:
                destination = Path()
                for part in relative.parts[:-1]:
                    child = destination / part
                    child_key = child.as_posix().casefold()
                    if child_key in files:
                        raise ValueError(f"El mod {name} usa un archivo como carpeta: {child}")
                    destination = directories.setdefault(child_key, child)
                if key in directories:
                    raise ValueError(f"El mod {name} reemplaza una carpeta por un archivo: {relative}")
                relative = destination / relative.name
            files[key] = (relative, source)
    yield from ((key, relative, source) for key, (relative, source) in files.items())
    for key, entries in aliases.items():
        for relative, source in entries:
            yield key, relative, source


def launch(base, state_dir, available, selected, launcher, arguments):
    environment = os.environ.copy()
    environment["RE3_RADIO_SPEAKERS"] = "1" if (state_dir / "radio-speakers").is_file() else "0"
    if not selected:
        environment["RE3_ASSET_VIEW"] = str(base)
        return subprocess.run([str(launcher), *arguments], env=environment, check=False).returncode

    identity = hashlib.sha256(json.dumps(selected).encode()).hexdigest()[:20]
    profile = state_dir / "profiles" / identity
    profile.mkdir(parents=True, exist_ok=True)
    saves = profile / "userfiles"
    saves.mkdir(exist_ok=True)
    with (profile / ".launch.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        with tempfile.TemporaryDirectory(prefix="gta3-mod-view.", dir=Path.home()) as directory:
            view = Path(directory)
            for key, relative, source in overlay(base, available, selected):
                target = view / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                if key in WRITABLE_CACHE:
                    shutil.copyfile(source, target)
                else:
                    target.symlink_to(source)
            (view / "userfiles").symlink_to(saves, target_is_directory=True)
            (view / "mp3").mkdir(exist_ok=True)
            if (base / "FreeRoamPlus").is_dir():
                (view / "FreeRoamPlus").symlink_to(base / "FreeRoamPlus", target_is_directory=True)
            ini = profile / "re3.ini"
            if ini.is_file() or (base / "re3.ini").is_file():
                shutil.copyfile(ini if ini.is_file() else base / "re3.ini", view / "re3.ini")
            environment["RE3_ASSET_VIEW"] = str(view)
            try:
                return subprocess.run([str(launcher), *arguments], env=environment, check=False).returncode
            finally:
                if (view / "re3.ini").is_file():
                    store(ini, (view / "re3.ini").read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, required=True)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("list")
    commands.add_parser("menu")
    selection = commands.add_parser("select")
    selection.add_argument("names", nargs="*")
    play = commands.add_parser("launch")
    play.add_argument("launcher", type=Path)
    play.add_argument("arguments", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    try:
        base = args.base.resolve(strict=True)
        mods, state_dir = base / "modloader", base / ".gta3-mods"
        if mods.is_symlink() or state_dir.is_symlink():
            raise ValueError("El directorio de mods y su configuración deben quedar dentro de los datos del juego")
        mods.mkdir(exist_ok=True)
        state_dir.mkdir(exist_ok=True)
        state = state_dir / "active.json"
        available, active = installed(mods), read_selection(state)
        if args.command == "list":
            print(json.dumps({"available": list(available), "active": active}, ensure_ascii=False))
            return 0
        if args.command == "menu":
            # Keep this preference out of the mod list and save-profile hash.
            tag = "FreeRoamPlus: nombres de locutores"
            flag = state_dir / "radio-speakers"
            current = ([tag] if flag.is_file() else []) + active
            chosen = choose([tag, *available], current)
            if chosen is current:
                return 0
            names = [name for name in chosen if name != tag]
        else:
            names = args.names if args.command == "select" else active
        if args.command == "launch":
            missing = [name for name in names if name not in available]
            if missing:
                print("Mods retirados: " + ", ".join(missing), file=sys.stderr)
                names = [name for name in names if name in available]
        if len(set(names)) != len(names) or any(name not in available for name in names):
            raise ValueError("La selección contiene mods duplicados o ausentes")
        if args.command == "launch":
            return launch(base, state_dir, available, names, args.launcher.resolve(strict=True), args.arguments)
        for name in names:
            file_map(available[name], mod=True)
        if args.command == "menu":
            if tag in chosen:
                store(flag, b"1")
            else:
                flag.unlink(missing_ok=True)
        store(state, (json.dumps(names, ensure_ascii=False) + "\n").encode("utf-8"))
    except (OSError, ValueError) as error:
        print(f"Gestor de mods: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
