# Copyright (c) 2026 Nelaric Contributors
"""Describe the three Cook engine hosts and their five game targets."""

from __future__ import annotations

from dataclasses import dataclass


@dataclass(frozen=True)
class Host:
    key: str
    runner: str
    system: str
    platform: str
    arch: str


@dataclass(frozen=True)
class Game:
    label: str
    host: Host
    platform: str
    arch: str
    cook: str
    runtime: str | None = "desktop"

    @property
    def cook_target(self):
        return f"{self.platform}/{self.arch}"


WINDOWS = Host("windows-x64", "windows-2022", "Windows", "Win64", "x64")
LINUX = Host("linux-x64", "ubuntu-24.04", "Linux", "Linux", "x64")
APPLE = Host("macos-arm64", "macos-15", "Darwin", "Mac", "arm64")

EDITORS = {host.key: host for host in (WINDOWS, LINUX, APPLE)}
GAMES = {
    WINDOWS.key: Game("Windows x86_64", WINDOWS, "Win64", "x64", "Windows"),
    LINUX.key: Game("Linux x86_64", LINUX, "Linux", "x64", "Linux"),
    APPLE.key: Game("macOS Apple Silicon ARM64", APPLE, "Mac", "arm64", "Mac"),
    "android-arm64": Game("Android ARM64", LINUX, "Android", "arm64", "Android_ASTC", "android-emulator"),
    "ios-arm64": Game("iOS ARM64", APPLE, "IOS", "arm64", "IOS", runtime=None),
}

# Each job gets its own SDK session for its existing host and toolchain.
EDITOR_JOBS = {
    **{f"editor-{key}": (host, f"Editor / {GAMES[key].label}") for key, host in EDITORS.items()},
    "editor-windows-host": (WINDOWS, "Editor / Windows x86_64 Host"),
    "editor-linux-blueprint": (LINUX, "Editor / Linux x86_64 Blueprint"),
}

# The packaged probe runs each group in one session. Native link, Cook, both
# package loads and the WASM callbacks remain mandatory on every runtime.
GAME_PROBES = {
    "Win64": ("selection", ("VersionPin", "DigestPin", "WrongPin", "Disabled", "PreferredOrder", "MissingRequired")),
    "Linux": ("archive", ("Empty", "Truncated", "Magic", "InvalidPolicy", "Untrusted")),
    "Android": ("events", ("ManualOrigin", "MemoryInput", "LoadEvents", "IndependentLeases", "SessionGrants")),
    "Mac": ("identity", ("PackageRoot", "DistinctRevisions")),
}
