#!/bin/sh
set -eu

studio_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
build_dir=${PICOWARE_STUDIO_BUILD_DIR:-"$studio_dir/build"}
build_editor() {
    if [ ! -f "$build_dir/CMakeCache.txt" ]; then
        echo "Configuring Pico Scene Studio"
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
    jobs="${CMAKE_BUILD_PARALLEL_LEVEL:-}"
    if [ -z "$jobs" ]; then
        jobs=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || sysctl -n hw.logicalcpu 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
        case "$jobs" in ''|*[!0-9]*|0) jobs=4;; esac
    fi
    echo "Building Pico Scene Studio"
    cmake --build "$build_dir" --config Release --target pico-scene-studio --parallel "$jobs"
}

# The progress window runs just the build in a child shell. Keep the final
# exec here so the editor gets the original arguments, environment and PID.
progress="$studio_dir/packaging/build_progress.py"
if [ "${_STUDIO_BUILD_ONLY:-}" = 1 ]; then
    build_editor
    exit 0
elif [ -f "$progress" ] && command -v python3 >/dev/null 2>&1 &&
     [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && [ -z "${QT_QPA_PLATFORM:-}" ] &&
     [ "${1:-}" != --version ] && [ "${1:-}" != --check-install ]; then
    _STUDIO_BUILD_ONLY=1 python3 "$progress" "$studio_dir/start-editor.sh"
else
    build_editor
fi

for dir in "$build_dir" "$build_dir/Release"; do
    for app in "$dir/pico-scene-studio.app/Contents/MacOS/pico-scene-studio" "$dir/pico-scene-studio"; do
        if [ -x "$app" ]; then exec "$app" "$@"; fi
    done
done
echo "Cannot find the built editor in $build_dir" >&2
exit 1
