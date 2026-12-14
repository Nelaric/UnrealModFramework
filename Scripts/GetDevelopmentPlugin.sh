#!/usr/bin/env sh
# Copyright (c) 2026 Nelaric Contributors

set -eu

root=$(CDPATH= cd -P "$(dirname "$0")/.." && pwd)
source="$root/UnrealPlugins/ModRuntime"
tools="$source/Tools/build"
case "$(uname -s):$(uname -m)" in
    Linux:x86_64|Linux:amd64) package=Linux-x64; library=libclang.so ;;
    Darwin:x86_64) package=Mac-universal; library=libclang-x64.dylib ;;
    Darwin:arm64) package=Mac-universal; library=libclang-arm64.dylib ;;
    *) echo 'Export requires Linux x64 or macOS x64/ARM64.' >&2; exit 1 ;;
esac
vendor="$source/Tools/ThirdParty"
clang_root="$vendor/libclang"

if [ ! -f "$source/ModRuntime.uplugin" ]; then
    echo 'ModRuntime.uplugin is missing from this checkout.' >&2
    exit 1
fi

if [ ! -x "$tools/ModTool/ModTool" ]; then
    echo "Build ModTool with sh UnrealPlugins/ModRuntime/Tools/Build.sh first." >&2
    exit 1
fi
for file in "$clang_root/lib/$library" "$clang_root/lib/clang/21/include/stddef.h" "$vendor/CMake/$package/bin/cmake"; do
    if [ ! -f "$file" ]; then
        echo "Missing $file. Restore the bundled host tools from Git." >&2
        exit 1
    fi
done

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
        -o -path './Tools/ThirdParty/CMake' -o -path './Tools/ThirdParty/libclang' \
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
# Preserve the paths used by Build.sh and UHT.
output_vendor="$plugin/Tools/ThirdParty"
mkdir -p "$output_vendor/CMake" "$output_vendor/libclang/lib"
cp -pR "$vendor/CMake/$package" "$output_vendor/CMake/"
cp -pR "$clang_root/licenses" "$output_vendor/libclang/"
cp -pR "$clang_root/lib/clang" "$output_vendor/libclang/lib/"
cp -p "$clang_root/lib/$library" "$output_vendor/libclang/lib/"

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
