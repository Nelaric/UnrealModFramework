#!/usr/bin/env sh
# Copyright (c) 2026 Nelaric Contributors

set -eu

dir=$(CDPATH= cd -P "$(dirname "$0")" && pwd)
case "$1" in
    guard) tool=${UMF_MBT_EXECUTABLE:-"$dir/build/ModBuildTool/ModBuildTool"} ;;
    capture-editor-inputs|record-editor-build)
        if [ -n "${UMF_SDK_CONTRACT_ROOT-}${UMF_UBT_ANALYSIS-}" ]; then exit 0; fi
        tool=${UMF_MBT_EXECUTABLE:-"$dir/build/ModBuildTool/ModBuildTool"}
        if [ ! -x "$tool" ]; then exit 0; fi
        exec "$tool" "$1" --project "$2" --engine "$3" --target "$4" --platform "$5" --configuration "$6"
        ;;
    editor-sdk-task) tool="$dir/build/ModBuildTool/ModBuildTool" ;;
    development|build-author-sdk) tool="$dir/build/ModSDKTool/ModSDKTool" ;;
    *) exit 1 ;;
esac
if [ "$1" != guard ] || [ -z "${UMF_MBT_ACTION_EXPORT-}" ] || [ ! -x "$tool" ]; then
    for name in ModBuildTool ModHeaderTool ModSourceTool ModSDKTool; do
        if [ ! -x "$dir/build/$name/$name" ]; then
            sh "$dir/Build.sh" --setup --jobs 4
            break
        fi
    done
fi
case "$1" in
    guard) exec "$tool" stage-ue-host-sources --project "$2" --target "$3" --platform "$4" --configuration "$5" ;;
    editor-sdk-task) exec "$tool" editor-sdk-task --task "$2" ;;
    development) exec "$tool" build-development --project "$2" --engine "$3" ;;
    build-author-sdk) exec "$tool" build-author-sdk --project "$2" --engine "$3" ;;
esac
