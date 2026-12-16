#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 4 ]]; then
    printf 'Uso: %s SYSROOT_FOCAL OVERLAY_DEPS BUILD_DIR sdl2|glfw\n' "$0" >&2
    exit 2
fi

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
sysroot=$(realpath -e -- "$1")
overlay=$(realpath -e -- "$2")
build_dir=$(realpath -m -- "$3")
backend=$4

target=aarch64-linux-gnu
gcc_dir="$sysroot/usr/lib/gcc/$target/9"
target_lib="$sysroot/usr/lib/$target"
overlay_lib="$overlay/usr/lib/$target"
runtime_paths="$overlay_lib:$target_lib:$target_lib/pulseaudio:$sysroot/lib/$target"
linker_flags="-Wl,-rpath-link,$runtime_paths"

case "$backend" in
    sdl2)
        graphics=(-DLIBRW_GL3_GFXLIB=SDL2 -DLIBRW_FORCE_GLES=ON -DRE3_SNES_PAD=ON)
        ;;
    glfw)
        graphics=(-DLIBRW_GL3_GFXLIB=GLFW -DLIBRW_FORCE_GLES=OFF -DRE3_SNES_PAD=OFF
                  "-Dglfw3_DIR=$overlay_lib/cmake/glfw3")
        linker_flags+=" -Wl,--as-needed"
        ;;
    *)
        printf 'Backend desconocido: %s\n' "$backend" >&2
        exit 2
        ;;
esac

for required in "$gcc_dir/crtbeginS.o" "$overlay_lib/libopenal.so" "$overlay_lib/libmpg123.so"; do
    if [[ ! -r "$required" ]]; then
        printf 'Falta la dependencia ARM64: %s\n' "$required" >&2
        exit 1
    fi
done

export PKG_CONFIG_SYSROOT_DIR="$sysroot"
export PKG_CONFIG_LIBDIR="$target_lib/pkgconfig:$sysroot/usr/share/pkgconfig"
unset PKG_CONFIG_PATH
flags="--gcc-install-dir=$gcc_dir -mcpu=cortex-a35 -mno-outline-atomics"
if [[ ${RE3_ARM64_THINLTO:-0} == 1 ]]; then
    flags+=" -flto=thin"
    linker_flags+=" -fuse-ld=lld -Wl,--thinlto-jobs=2"
fi
case ${RE3_ARM64_PGO:-} in
    '') ;;
    generate)
        flags+=" -fprofile-generate"
        ;;
    *)
        profile=$(realpath -e -- "$RE3_ARM64_PGO")
        [[ -f "$profile" ]]
        flags+=" -fprofile-use=\"$profile\""
        ;;
esac

native_vulkan=(-DRE3_NATIVE_VULKAN=OFF)
if [[ ${RE3_ARM64_NATIVE_VULKAN:-0} == 1 ]]; then
    if [[ $backend != sdl2 ]]; then
        printf '%s\n' 'El dispositivo Vulkan nativo requiere SDL2.' >&2
        exit 2
    fi
    : "${RE3_ARM64_VULKAN_SYSROOT:?Define el sysroot Vulkan ARM64}"
    vulkan_sysroot=$(realpath -e -- "$RE3_ARM64_VULKAN_SYSROOT")
    vulkan_include="$build_dir/vulkan-headers"
    mkdir -p -- "$vulkan_include"
    cp -a -- "$vulkan_sysroot/usr/include/vulkan" "$vulkan_sysroot/usr/include/vk_video" "$vulkan_include/"
    native_vulkan=(-DRE3_NATIVE_VULKAN=ON -DPython3_EXECUTABLE=/usr/bin/python3
        "-DVulkan_INCLUDE_DIR=$vulkan_include"
        "-DVulkan_LIBRARY=$vulkan_sysroot/usr/lib/$target/libvulkan.so.1")
    linker_flags+=" -fuse-ld=lld -Wl,--allow-shlib-undefined"
fi

librw_stage="$build_dir/librw-source"
mkdir -p -- "$librw_stage"
cmake -E copy_directory "$source_dir/vendor/librw" "$librw_stage"
sed -i 's/\r$//' "$librw_stage/src/gl/gl3device.cpp"
patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$source_dir/tools/r36h/librw-gl-context.patch"
patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$source_dir/tools/r36h/librw-sdl-panel.patch"
if [[ ${RE3_ARM64_ACTIVE_UNIFORMS:-0} == 1 ]]; then
    sed -i 's/\r$//' "$librw_stage/src/gl/gl3shader.cpp" "$librw_stage/src/gl/rwgl3shader.h"
    patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$source_dir/tools/r36h/librw-gl-active-uniforms.patch"
fi
if [[ ${RE3_ARM64_VAOS:-0} == 1 ]]; then
    if [[ $backend != sdl2 ]]; then
        printf '%s\n' 'La variante VAO de diagnÃ³stico requiere SDL2 y OpenGL ES 3.' >&2
        exit 2
    fi
    flags+=" -DRW_GL_USE_VAOS"
    sed -i 's/\r$//' "$librw_stage/src/gl/gl3immed.cpp" "$librw_stage/src/gl/gl3pipe.cpp"
    patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$source_dir/tools/r36h/librw-gl-vao.patch"
fi

if [[ ${RE3_ARM64_NATIVE_VULKAN:-0} == 1 ]]; then
    sed -i 's/\r$//' "$librw_stage/src/engine.cpp" "$librw_stage/src/rwengine.h"
    patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$source_dir/tools/r36h/librw-native-device.patch"
    sed -i 's/\r$//' "$librw_stage/src/clump.cpp" "$librw_stage/src/rwobjects.h"
    patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$source_dir/tools/r36h/librw-native-atomic.patch"
    sed -i 's/\r$//' "$librw_stage/src/gl/gl3raster.cpp" "$librw_stage/src/d3d/d3d8.cpp"
    sed -i 's/\r$//' "$librw_stage/src/d3d/rwd3d.h"
    pal8_patch="$source_dir/tools/r36h/librw-pal8-r17.patch"
    if ! patch --force --dry-run -R --fuzz=0 -d "$librw_stage" -p1 < "$pal8_patch" >/dev/null; then
        patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$pal8_patch"
    fi
    patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$source_dir/tools/r36h/librw-native-raster.patch"
    sed -i 's/\r$//' "$librw_stage/src/gl/gl3skin.cpp" "$librw_stage/src/gl/gl3matfx.cpp"
    patch --batch --forward --fuzz=0 -d "$librw_stage" -p1 < "$source_dir/tools/r36h/librw-native-plugin-shaders.patch"
fi

cmake -S "$source_dir" -B "$build_dir" -G Ninja \
    -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
    -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 \
    -DCMAKE_C_COMPILER_TARGET="$target" -DCMAKE_CXX_COMPILER_TARGET="$target" \
    -DCMAKE_SYSROOT="$sysroot" "-DCMAKE_FIND_ROOT_PATH=$overlay;$sysroot" \
    -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
    "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" \
    "-DCMAKE_EXE_LINKER_FLAGS=$linker_flags" -DCMAKE_SKIP_RPATH=ON \
    "-DOPENAL_INCLUDE_DIR=$overlay/usr/include/AL" "-DOPENAL_LIBRARY=$overlay_lib/libopenal.so" \
    "-Dmpg123_INCLUDE_DIR=$overlay/usr/include" "-Dmpg123_LIBRARIES=$overlay_lib/libmpg123.so" \
    "-DRE3_LIBRW_SOURCE_DIR=$librw_stage" \
    "-DRE3_VULKAN_IM2D_CAPTURE=${RE3_ARM64_VULKAN_CAPTURE:-OFF}" \
    -DLIBRW_PLATFORM=GL3 "${graphics[@]}" "${native_vulkan[@]}" -DCMAKE_BUILD_TYPE=Release -DRE3_INSTALL=OFF
cmake --build "$build_dir"
sha256sum "$build_dir/src/re3"
