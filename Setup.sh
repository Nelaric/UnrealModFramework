#!/usr/bin/env sh
# Copyright (c) 2026 Nelaric Contributors

set -eu

repo_dir=$(CDPATH= cd -P "$(dirname "$0")" && pwd)
exec sh "$repo_dir/ModRuntime/Tools/Build.sh" --setup "$@"
