# Copyright (c) 2026 Nelaric Contributors
"""Build one host tool and export both dependency sets, or export the full source."""

import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path, PurePosixPath

from archive import write_archive
from dependencies import HOSTS, Host, include_dependency
from layout import prepare_plugin, prepare_tool

ROOT = Path(__file__).resolve().parents[2]
PLUGINS = ROOT / "UnrealPlugins"
CORE = PurePosixPath("ModFramework")
TOOLS = CORE / "Tools"
VENDOR = CORE / "ThirdParty"
OUTPUT = ROOT / "dist"
VERSION_PATTERN = r"[0-9]+\.[0-9]+\.[0-9]+(?:-[A-Za-z0-9.-]+)?(?:\+[A-Za-z0-9.-]+)?"


def release_prefix() -> str:
    """Derive all archive names from the core plugin at the pinned commit."""
    descriptor = PLUGINS / CORE / "ModFramework.uplugin"
    version = json.loads(descriptor.read_text(encoding="utf-8-sig"))["VersionName"]
    if not re.fullmatch(VERSION_PATTERN, version):
        raise ValueError(f"Invalid plugin version: {version!r}")
    return f"UnrealModFramework-v{version}"


def tracked_paths(*patterns: str | PurePosixPath) -> list[PurePosixPath]:
    """Resolve Git pathspecs relative to UnrealPlugins, excluding local build output."""
    tracked = subprocess.check_output(["git", "ls-files", "-z", "--", *patterns], cwd=PLUGINS)
    return [PurePosixPath(name) for name in tracked.decode("utf-8").split("\0") if name]


def plugin_files() -> dict[PurePosixPath, Path]:
    """Include the core and every sibling extension with a tracked plugin descriptor."""
    descriptors = tracked_paths(":(glob)ModExtensions_*/*.uplugin")
    plugins = [CORE, *(descriptor.parent for descriptor in descriptors)]
    files = {}
    for path in tracked_paths(*plugins):
        if path.name not in {".gitignore", ".gitattributes"}:
            files[path] = PLUGINS / path
    for plugin in plugins:
        for name in ("LICENSE", "NOTICE.md"):
            files[plugin / name] = ROOT / name
    return files


def build_tool(plugin: Path, host: Host) -> Path:
    """Compile a release executable once with the repository's bundled CMake."""
    machine = platform.machine().lower()
    arch = {"amd64": "x64", "x86_64": "x64", "aarch64": "arm64"}.get(machine, machine)
    if (platform.system(), arch) != (host.system, host.arch):
        raise ValueError(f"Expected a native {host.name} runner")
    tools = plugin / "Tools"
    prepare_tool(tools)
    environment = os.environ.copy()
    if host.system == "Darwin":
        environment["CXXFLAGS"] = (environment.get("CXXFLAGS", "") + " -D_LIBCPP_ENABLE_EXPERIMENTAL").strip()
    command = [tools / "Build.bat"] if host.system == "Windows" else ["sh", tools / "Build.sh"]
    subprocess.run(command, cwd=plugin, env=environment, check=True)
    return tools / "build/ModTool"


def distribution(
    files: dict[PurePosixPath, Path], plugin: Path, binary: Path, host: Host, full: bool
) -> dict[PurePosixPath, Path]:
    """Keep one executable in Tools, and relocate its runtime dependencies to ThirdParty."""
    result = {}
    for path, file in files.items():
        if path.is_relative_to(TOOLS / "ThirdParty"):
            path = VENDOR / path.relative_to(TOOLS / "ThirdParty")
        elif path.is_relative_to(TOOLS):
            continue
        if path.is_relative_to(VENDOR) and not include_dependency(path.relative_to(VENDOR), host, full):
            continue
        result[path] = file
    result[TOOLS / host.executable] = binary / host.executable
    for license_file in (binary / "Licenses").iterdir():
        result[CORE / "Licenses" / license_file.name] = license_file
    result[CORE / "Build/verify_macho_hooks.py"] = plugin / "Build/verify_macho_hooks.py"
    return result


def publish_path(key: str, filename: str, files: dict[PurePosixPath, Path]) -> None:
    """Write a finished archive and expose its path to the upload step."""
    output = OUTPUT / filename
    write_archive(output, files)
    with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as stream:
        print(f"{key}={output.as_posix()}", file=stream)


def main() -> None:
    """Produce the requested CD job's archives from an isolated staging directory."""
    target = sys.argv[1]
    prefix = release_prefix()
    files = plugin_files()
    if target == "source":
        publish_path("source", f"{prefix}-Source.tar.gz", files)
        return

    host = HOSTS[target]
    with tempfile.TemporaryDirectory(prefix="umf-", dir=os.environ.get("RUNNER_TEMP")) as directory:
        stage = Path(directory)
        for name, file in files.items():
            output = stage / name
            output.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(file, output)
            files[name] = output

        plugin = stage / CORE
        binary = build_tool(plugin, host)
        prepare_plugin(plugin)
        for key, suffix in (("single", ""), ("full", "-Full")):
            selected = distribution(files, plugin, binary, host, key == "full")
            publish_path(key, f"{prefix}-{host.name}{suffix}{host.extension}", selected)


if __name__ == "__main__":
    try:
        main()
    except (KeyError, ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
