#!/bin/sh
set -eu

studio_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
build_dir=${PICOWARE_STUDIO_BUILD_DIR:-"$studio_dir/build"}
if [ ! -f "$build_dir/CMakeCache.txt" ]; then
    if [ "$(uname -s)" = Darwin ] && command -v brew >/dev/null 2>&1; then
        # A single Qt prefix that carries every module we link (Widgets,
        # Multimedia, Test). qtbase alone omits Multimedia, and Qt's component
        # search uses NO_DEFAULT_PATH, so a second prefix cannot rescue it.
        qt=$(brew --prefix qt 2>/dev/null || brew --prefix)
        archive=$(brew --prefix libarchive)
        cmake -S "$studio_dir" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_PREFIX_PATH="$qt;$archive" -DLibArchive_ROOT="$archive"
    else
        cmake -S "$studio_dir" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release
    fi
fi
cmake --build "$build_dir" --config Release --target pico-scene-studio --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
for dir in "$build_dir" "$build_dir/Release"; do
    for app in "$dir/pico-scene-studio.app/Contents/MacOS/pico-scene-studio" "$dir/pico-scene-studio"; do
        if [ -x "$app" ]; then exec "$app" "$@"; fi
    done
done
echo "Cannot find the built editor in $build_dir" >&2
exit 1
