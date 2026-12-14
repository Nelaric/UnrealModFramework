#!/usr/bin/env sh
# Copyright (c) 2026 Nelaric Contributors

set -eu

root=$(CDPATH= cd -P "$(dirname "$0")/.." && pwd)
source="$root/UnrealPlugins/ModFramework"
tools="$source/Tools/build"
case "$(uname -s):$(uname -m)" in
    Linux:x86_64|Linux:amd64) package=Linux-x64; library=libclang.so ;;
    Darwin:x86_64) package=Mac-universal; library=libclang-x64.dylib ;;
    Darwin:arm64) package=Mac-universal; library=libclang-arm64.dylib ;;
    *) echo 'Export requires Linux x64 or macOS x64/ARM64.' >&2; exit 1 ;;
esac
vendor="$source/Tools/ThirdParty"
clang_root="$vendor/libclang"

if [ ! -f "$source/ModFramework.uplugin" ]; then
    echo 'ModFramework.uplugin is missing from this checkout.' >&2
    exit 1
fi

if [ ! -x "$tools/ModTool/ModTool" ]; then
    echo "Build ModTool with sh UnrealPlugins/ModFramework/Tools/Build.sh first." >&2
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
stage=$(mktemp -d "$dist/.ModFramework-XXXXXXXX")
plugin="$stage/ModFramework"
output_tools="$plugin/Tools/build"
mkdir "$plugin"

# Both plugins are exported from source, without build caches or host-specific intermediates.
copy_plugin() (
    cd "$1"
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
        ' sh "$2" {} +
    cp -p "$root/LICENSE" "$root/NOTICE.md" "$2/"
)

copy_plugin "$source" "$plugin"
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

extension=ModExtensions_Distribution
mkdir "$stage/$extension"
copy_plugin "$root/UnrealPlugins/$extension" "$stage/$extension"

for name in ModFramework "$extension"; do
    if [ ! -f "$stage/$name/$name.uplugin" ]; then
        echo "Missing $name.uplugin in the staged plugin." >&2
        exit 1
    fi
    if [ -e "$dist/$name" ] || [ -L "$dist/$name" ]; then
        if [ ! -f "$dist/$name/$name.uplugin" ]; then
            echo "Cannot replace '$dist/$name' because it is missing $name.uplugin." >&2
            exit 1
        fi
    fi
done

for name in ModFramework "$extension"; do
    output="$dist/$name"
    if [ -e "$output" ]; then
        mv "$output" "$stage/previous-$name"
    fi
    if ! mv "$stage/$name" "$dist"; then
        if [ -e "$stage/previous-$name" ] && [ ! -e "$output" ]; then
            mv "$stage/previous-$name" "$output"
        fi
        exit 1
    fi
    printf '%s\n' "$output"
done
rm -rf "$stage"
