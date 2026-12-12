#!/usr/bin/env sh
# Copyright (c) 2026 Nelaric Contributors

set -eu

root=$(CDPATH= cd -P "$(dirname "$0")/.." && pwd)
source="$root/ModRuntime"
tools="$source/Tools/build"
system=$(uname -s)
case "$(uname -m)" in
    x86_64|amd64) arch=x64 ;;
    aarch64|arm64) arch=arm64 ;;
    *) echo 'Setup supports x64 and ARM64 here.' >&2; exit 1 ;;
esac
receipt="libclang-$system-$arch.path"

if [ ! -f "$source/ModRuntime.uplugin" ]; then
    echo 'ModRuntime.uplugin is missing from this checkout.' >&2
    exit 1
fi

require_setup_file() {
    if [ ! -f "$1" ]; then
        echo "Missing $1. Run sh Setup.sh in this checkout first." >&2
        exit 1
    fi
}

require_setup_file "$tools/$receipt"
library="$tools/$(cat "$tools/$receipt")"
require_setup_file "$library"
clang_root=$(CDPATH= cd -P "$(dirname "$library")/.." && pwd)
require_setup_file "$tools/ModTool/ModTool"

dist="$source/Intermediate/Dist"
mkdir -p "$dist"
dist=$(CDPATH= cd -P "$dist" && pwd)
stage=$(mktemp -d "$dist/.ModRuntime-XXXXXXXX")
plugin="$stage/ModRuntime"
output_tools="$plugin/Tools/build"
mkdir "$plugin"

# Copy the plugin tree without existing build caches.
(
    cd "$source"
    find . \( -path './Tools/build' -o -path './Tools/.tool' -o -path './ThirdParty/Wasmtime/.cache' \
        -o -name Binaries -o -name Intermediate -o -name Saved \
        -o -name DerivedDataCache -o -name obj -o -name .vs -o -name .git -o -name .idea \
        -o -name .vscode -o -name __pycache__ -o -name 'cmake-build-*' \) -prune -o \
        -type f ! -name '*.ubtplugin.csproj.props' ! -name '*.modsource-lock' -exec sh -ec '
            plugin=$1
            shift
            for file; do
                mkdir -p "$plugin/${file%/*}"
                cp -p "$file" "$plugin/$file"
            done
        ' sh "$plugin" {} +
)
cp -p "$root/LICENSE" "$root/NOTICE.md" "$plugin/"

mkdir -p "$output_tools/ModTool"
cp -p "$tools/ModTool/ModTool" "$output_tools/ModTool/"
cp -pR "$tools/ModTool/Licenses" "$output_tools/ModTool/"
mkdir -p "$plugin/Tools/.tool/libclang"
cp -pR "$clang_root" "$plugin/Tools/.tool/libclang/"
printf '../.tool/libclang/%s/lib/%s\n' "${clang_root##*/}" "${library##*/}" > "$output_tools/$receipt"

# Providers are sibling plugins, so a game only copies the adapters it ships.
for provider in "$root"/Providers/ModDistribution*; do
    [ -d "$provider" ] || continue
    name=${provider##*/}
    [ -f "$provider/$name.uplugin" ] || continue
    destination="$dist/Providers/$name"
    mkdir -p "$destination"
    cp -p "$provider/$name.uplugin" "$destination/"
    (
        cd "$provider"
        find Source -type f ! -name '*.modsource-lock' -exec sh -ec '
            destination=$1
            shift
            for file; do
                mkdir -p "$destination/${file%/*}"
                cp -p "$file" "$destination/$file"
            done
        ' sh "$destination" {} +
    )
done

output="$dist/ModRuntime"
if [ -e "$output" ] || [ -L "$output" ]; then
    if [ ! -f "$output/ModRuntime.uplugin" ]; then
        echo "Cannot replace '$output' because it is missing ModRuntime.uplugin." >&2
        exit 1
    fi
    mv "$output" "$stage/previous"
fi
if ! mv "$plugin" "$dist"; then
    if [ -e "$stage/previous" ] && [ ! -e "$output" ]; then
        mv "$stage/previous" "$output"
    fi
    exit 1
fi
rm -rf "$stage"
printf '%s\n' "$output"
