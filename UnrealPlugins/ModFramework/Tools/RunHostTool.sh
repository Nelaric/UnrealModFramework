#!/usr/bin/env sh
# Copyright (c) 2026 Nelaric Contributors

set -eu

dir=$(CDPATH= cd -P "$(dirname "$0")" && pwd)
installed="$dir/build/ModTool/ModTool"
case "${1-} ${2-}" in
    "build stage-host-sources")
        tool=${UMF_MOD_TOOL_EXECUTABLE:-"$installed"}
        if [ ! -x "$installed" ] && { [ -z "${UMF_MBT_ACTION_EXPORT-}" ] || [ ! -x "$tool" ]; }; then
            sh "$dir/Build.sh" --target ModTool
        fi
        ;;
    "build capture-editor-inputs"|"build record-editor-build")
        # Analysis and contract-only runs leave the linked Editor evidence intact.
        if [ -n "${UMF_SDK_CONTRACT_ROOT-}${UMF_UBT_ANALYSIS-}" ]; then exit 0; fi
        tool=${UMF_MOD_TOOL_EXECUTABLE:-"$installed"}
        if [ ! -x "$tool" ]; then exit 0; fi
        ;;
    "sdk build-author-sdk")
        tool="$installed"
        if [ ! -x "$tool" ]; then sh "$dir/Build.sh" --target ModTool; fi
        ;;
    *) exit 1 ;;
esac
exec "$tool" "$@"
