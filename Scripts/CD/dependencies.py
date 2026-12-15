# Copyright (c) 2026 Nelaric Contributors
"""Select the platform-specific parts of the plugin's vendored dependencies."""

from dataclasses import dataclass
from pathlib import PurePosixPath


@dataclass(frozen=True)
class Host:
    """A build machine and the matching single-platform dependency directories."""

    name: str
    system: str
    arch: str
    cmake: str
    libclang: str
    wasmtime: str

    @property
    def executable(self) -> str:
        return "ModTool.exe" if self.system == "Windows" else "ModTool"

    @property
    def extension(self) -> str:
        return ".zip" if self.system == "Windows" else ".tar.gz"


HOSTS = {
    "windows": Host("Windows-x86_64", "Windows", "x64", "Windows-x64", "libclang.dll", "Win64"),
    "linux": Host("Linux-x86_64", "Linux", "x64", "Linux-x64", "libclang.so", "Linux"),
    "macos": Host("macOS-arm64", "Darwin", "arm64", "Mac-universal", "libclang-arm64.dylib", "Mac-arm64"),
}


def include_dependency(relative: PurePosixPath, host: Host, full: bool) -> bool:
    """Keep common resources and licenses alongside the requested native packages."""
    library, *parts = relative.parts
    if library == "CMake":
        return full or parts[0] == host.cmake
    if library == "libclang":
        if relative.suffix in {".dll", ".so", ".dylib"}:
            return full or relative.name == host.libclang
        return True
    if library == "Wasmtime":
        return full or len(parts) == 1 or parts[0] == host.wasmtime
    # Taskflow, nlohmann and the Clang C API headers are build inputs to ModTool.
    return False
