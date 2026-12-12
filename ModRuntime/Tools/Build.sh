#!/usr/bin/env sh
# Copyright (c) 2026 Nelaric Contributors

set -eu

script_dir=$(CDPATH= cd -P "$(dirname "$0")" && pwd)
cmake_command=${UMF_CMAKE_EXECUTABLE-}
if [ -z "$cmake_command" ]; then
    case "$(uname -s):$(uname -m)" in
        Linux:x86_64|Linux:amd64) cmake_command="$script_dir/ThirdParty/CMake/Linux-x64/bin/cmake" ;;
        Darwin:x86_64|Darwin:arm64) cmake_command="$script_dir/ThirdParty/CMake/Mac-universal/bin/cmake" ;;
        # A build machine can prepare tools for a different game target.
        Linux:aarch64|Linux:arm64) cmake_command=cmake ;;
        *) echo "Unsupported build host: $(uname -s) $(uname -m)" >&2; exit 1 ;;
    esac
fi
if ! command -v "$cmake_command" >/dev/null 2>&1; then
    echo "Missing or non-executable CMake: $cmake_command" >&2
    exit 1
fi

build_script="$script_dir/Build.cmake"
toolchain_dir=
target=all
jobs=${CMAKE_BUILD_PARALLEL_LEVEL-}
build_dir=
generator=${CMAKE_GENERATOR-}

usage() {
    echo "Usage: sh Build.sh [toolchain-directory] [--target name] [--jobs count] [--build-dir directory] [--generator name]" >&2
    exit 1
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --help) exec "$cmake_command" -DHELP=ON -P "$build_script" ;;
        --target|--jobs|--build-dir|--generator)
            [ "$#" -ge 2 ] && [ -n "$2" ] || usage
            case "$1" in
                --target) target=$2 ;;
                --jobs) jobs=$2 ;;
                --build-dir) build_dir=$2 ;;
                --generator) generator=$2 ;;
            esac
            shift 2
            ;;
        -*) usage ;;
        *)
            [ -z "$toolchain_dir" ] || usage
            toolchain_dir=$1
            shift
            ;;
    esac
done

set -- "-DTOOLCHAIN_DIR=$toolchain_dir" "-DTARGET=$target"
if [ -n "$build_dir" ]; then set -- "$@" "-DBUILD_DIR=$build_dir"; fi
if [ -n "$jobs" ]; then set -- "$@" "-DJOBS=$jobs"; fi
if [ -n "$generator" ]; then set -- "$@" "-DGENERATOR=$generator"; fi
exec "$cmake_command" "$@" -P "$build_script"
