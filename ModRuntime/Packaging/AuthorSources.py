# Copyright (c) 2026 Nelaric Contributors
"""Find native SDK sources within the author's UE module layout."""

import os
from collections import defaultdict
from pathlib import Path

from NativeReflection import include_names
from Submit import NATIVE_SOURCES, NATIVE_UNITS, files


def module_include_paths(root: Path) -> list[Path]:
    """Use the module root and the standard UE include directories."""
    if not root.is_dir():
        return []
    return [
        root,
        *(
            directory
            for module in sorted(root.iterdir())
            if module.is_dir()
            for directory in (module, module / "Public", module / "Private", module / "Classes")
            if directory.is_dir()
        ),
    ]


def reachable(roots: set[Path], edges: dict[Path, list[Path]]) -> set[Path]:
    pending = list(roots)
    visited = set(roots)
    while pending:
        for destination in edges.get(pending.pop(), ()):
            if destination not in visited:
                visited.add(destination)
                pending.append(destination)
    return visited


def module_sources(root: Path, sdk: Path) -> list[Path]:
    """Collect SDK consumers, their local includes, and associated implementations."""
    if not root.exists() and not root.is_symlink():
        return []
    sdk_headers = {path.relative_to(sdk) for path in sdk.rglob("*.h")}
    if not sdk_headers:
        return []
    candidates = {
        path
        for path in files(root)
        if path.suffix.lower() in NATIVE_SOURCES
        and len(path.relative_to(root).parts) > 1
        and not path.name.lower().endswith(".generated.h")
    }
    module_paths = module_include_paths(root)
    sdk_users = set()
    consumers = defaultdict(list)
    dependencies = defaultdict(list)
    for path in sorted(candidates):
        for name in include_names(path.read_text(encoding="utf-8-sig", errors="replace")):
            include = Path(name)
            local = Path(os.path.normpath(path.parent / include))
            if local not in candidates:
                if include in sdk_headers:
                    sdk_users.add(path)
                    continue
                local = next(
                    (
                        candidate
                        for directory in module_paths
                        if (candidate := Path(os.path.normpath(directory / include))) in candidates
                    ),
                    None,
                )
            if local is not None:
                consumers[local].append(path)
                dependencies[path].append(local)
                if (
                    path.suffix.lower() in NATIVE_UNITS
                    and path.stem == local.stem
                    and path.relative_to(root).parts[0] == local.relative_to(root).parts[0]
                ):
                    dependencies[local].append(path)
    return sorted(reachable(reachable(sdk_users, consumers), dependencies))
