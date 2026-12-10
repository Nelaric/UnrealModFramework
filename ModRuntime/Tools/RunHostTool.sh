#!/usr/bin/env sh
# Copyright (c) 2026 Nelaric Contributors

set -eu

dir=$(CDPATH= cd -P "$(dirname "$0")" && pwd)
unified="$dir/build/ModTool/ModTool"
group=build
case "$1" in
    guard) tool=${UMF_MBT_EXECUTABLE:-"$unified"} ;;
    capture-editor-inputs|record-editor-build)
        # Analysis and contract-only runs leave the linked Editor evidence intact.
        if [ -n "${UMF_SDK_CONTRACT_ROOT-}${UMF_UBT_ANALYSIS-}" ]; then exit 0; fi
        tool=${UMF_MBT_EXECUTABLE:-"$unified"}
        if [ ! -x "$tool" ] && [ -z "${UMF_MBT_EXECUTABLE-}" ]; then
            tool="$dir/build/ModBuildTool/ModBuildTool"
        fi
        if [ ! -x "$tool" ]; then exit 0; fi
        set -- "$1" --project "$2" --engine "$3" --target "$4" --platform "$5" --configuration "$6"
        if [ "$(basename "$tool")" = ModTool ]; then set -- build "$@"; fi
        exec "$tool" "$@"
        ;;
    editor-sdk-task) tool="$unified" ;;
    development|build-author-sdk) tool="$unified"; group=sdk ;;
    *) exit 1 ;;
esac
if [ ! -x "$unified" ] && { [ "$1" != guard ] || [ -z "${UMF_MBT_ACTION_EXPORT-}" ] || [ ! -x "$tool" ]; }; then
    sh "$dir/Build.sh" --setup
fi
case "$1" in
    guard) set -- stage-ue-host-sources --project "$2" --target "$3" --platform "$4" --configuration "$5" ;;
    editor-sdk-task) set -- editor-sdk-task --task "$2" ;;
    development) set -- build-development --project "$2" --engine "$3" ;;
    build-author-sdk) set -- build-author-sdk --project "$2" --engine "$3" ;;
esac
# COMPAT: Only the unified entry point consumes the command group.
if [ "$(basename "$tool")" = ModTool ]; then set -- "$group" "$@"; fi
exec "$tool" "$@"
