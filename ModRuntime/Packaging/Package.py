# Copyright (c) 2026 Nelaric Contributors
"""Build a complete Mod locally with the release data shipped in the game SDK."""

import os
import re
import shutil
import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path
from typing import BinaryIO

from AuthorSources import module_sources
from Service import check_release, manifest, package_targets, write_package
from Submit import (
    MAX_BYTES,
    MAX_FILES,
    encode,
    files,
    filesystem_path,
    read_json,
    require,
    safe_path,
    sdk_contract_path,
    transfer,
)
from Toolchain import HOST, compile_extension, cook, local_environment, local_package_kind, sdk_build_tool

NATIVE_INCLUDE = Path("Native/Include/SDK/Public")


def snapshot_sources(job: dict, snapshot: Path, sdk_includes: Path) -> list[dict]:
    """Copy the author's assets and native sources once for all target builds."""
    sources = []
    for folder in ("Content", "Native"):
        root = filesystem_path(Path(job[folder.lower()]))
        if folder == "Native" and not root.exists() and not root.is_symlink():
            continue
        sources.extend((source, folder + "/" + source.relative_to(root).as_posix()) for source in files(root))
    if "source" in job:
        root = filesystem_path(Path(job["source"]))
        sources.extend(
            (source, "Native/Source/" + source.relative_to(root).as_posix())
            for source in module_sources(root, filesystem_path(sdk_includes))
        )
    items = []
    total = 0
    for source, relative in sources:
        safe_path(relative)
        destination = filesystem_path(snapshot / relative)
        destination.parent.mkdir(parents=True, exist_ok=True)
        with source.open("rb") as incoming, destination.open("xb") as output:
            before = os.fstat(incoming.fileno())
            total += before.st_size
            require(len(items) < MAX_FILES and total <= MAX_BYTES, "The Mod source exceeds the package limits.")
            sha = transfer(incoming, output, before.st_size)
            after = os.fstat(incoming.fileno())
            require(
                before.st_size == after.st_size and before.st_mtime_ns == after.st_mtime_ns,
                f"Source changed while preparing the build: {relative}",
            )
        items.append({"path": relative, "size": before.st_size, "sha256": sha})
    return sorted(items, key=lambda item: item["path"])


def create_plugin(project: Path, logical: dict, content: Path) -> Path:
    """Install the snapshot's content as a DLC plugin of the SDK's cook project."""
    name = logical["pluginName"]
    plugins_root = project.parent / "Plugins"
    plugins_root.mkdir(exist_ok=True)
    descriptor = read_json(project)
    plugins = descriptor.setdefault("Plugins", [])
    require(
        all(p["Name"].casefold() != logical["modId"] for p in plugins)
        and all(p.stem.casefold() != logical["modId"] for p in plugins_root.rglob("*.uplugin")),
        "The Mod name conflicts with a game plugin.",
    )
    plugin = plugins_root / name
    filesystem_path(plugin).mkdir()
    shutil.copytree(filesystem_path(content), filesystem_path(plugin / "Content"))
    plugins.append({"Name": name, "Enabled": True})
    project.write_bytes(encode(descriptor))
    file = plugin / (name + ".uplugin")
    file.write_bytes(
        encode(
            {
                "FileVersion": 3,
                "Version": 1,
                "VersionName": logical["version"],
                "FriendlyName": name,
                "CanContainContent": True,
            }
        )
    )
    return file


def build_payload(
    root: Path, name: str, spec: tuple[str, str, str, str], release: dict, logical: dict, config: dict, work: Path
) -> Path:
    """Cook and stage one real target with its matching base release registry."""
    project = work / "Game" / config["project"]
    shutil.copytree(filesystem_path(root / "CookProject"), filesystem_path(project.parent), symlinks=True)
    snapshot = config["snapshot"]
    plugin = create_plugin(project, logical, snapshot / "Content")
    payload = work / "Payload"
    payload.mkdir()
    if logical["native"]:
        compile_extension(
            config,
            spec,
            snapshot / "Native",
            root / NATIVE_INCLUDE,
            payload / ("Native/Extension" + spec[3]),
            work,
        )
    stage = work / "Stage"
    cook(
        config["engine"],
        project,
        stage,
        release,
        [
            "-target=" + config["gameTarget"],
            f"-dlcname={plugin}",
            "-basedonreleaseversion=" + release["baseReleaseVersion"],
            f"-basedonreleaseversionroot={root / 'Targets' / name / 'Releases'}",
            f"-cookoutputdir={work / 'Cooked' / spec[2]}",
        ],
        config["environment"],
    )
    stage = filesystem_path(stage)
    marker = "/" + logical["modId"] + "/content/"
    for file in files(stage):
        relative = file.relative_to(stage).as_posix()
        if marker not in relative.casefold():
            continue
        require(relative.startswith(spec[2] + "/"), f"Unexpected UAT stage platform: {relative}")
        if spec[0] == "Mac" and ".app/Contents/UE/" in relative:
            relative = spec[2] + "/" + relative.split(".app/Contents/UE/", 1)[1]
        destination = filesystem_path(payload / "Content" / relative)
        destination.parent.mkdir(parents=True, exist_ok=True)
        require(not destination.exists(), f"Duplicate staged path {relative}")
        file.rename(destination)
    return filesystem_path(payload)


def package(job: dict, resources: Path, work: Path, output: BinaryIO) -> dict:
    """Build the target set declared by the installed, host-specific SDK."""
    sdk = read_json(resources / "PackagingSDK.json")
    kind = local_package_kind(HOST)
    require(
        sdk["format"] == "UMF.ModPackagingSDK" and sdk["schemaVersion"] == 1 and sdk["kind"] == kind,
        "Install the release SDK for this Editor platform.",
    )
    root = resources / "Packaging"
    matrix = package_targets(kind)
    releases = {}
    common = {"engineVersion": job["mod"]["engineVersion"], "sdkVersion": sdk["sdkVersion"]}
    for name, spec in matrix.items():
        target = root / "Targets" / name
        release = read_json(target / "GameRelease.json")
        check_release(name, release, common)
        registry = target / "Releases" / release["baseReleaseVersion"] / spec[2] / "AssetRegistry.bin"
        require(registry.is_file(), f"{name}: the Game SDK has no base release registry.")
        common = release
        releases[name] = release

    project = sdk["project"]
    require(
        Path(project).name == project
        and Path(project).suffix == ".uproject"
        and (root / "CookProject" / project).is_file(),
        "The Game SDK has no local cook project.",
    )
    require(re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", sdk["gameTarget"]), "Invalid SDK game target.")
    engine = Path(job["engine"]).resolve(strict=True)
    snapshot = work / "Source"
    items = snapshot_sources(job, snapshot, root / NATIVE_INCLUDE)
    logical = manifest(job["mod"], items, read_json(sdk_contract_path(resources)))
    require(
        all(p.stem.casefold() != logical["modId"] for p in (engine / "Plugins").rglob("*.uplugin")),
        "The Mod name conflicts with an engine plugin.",
    )
    if logical["native"]:
        for name, release in releases.items():
            require(release["backend"] == "Pak", f"{name}: native extensions require a Pak release.")
            require(
                not release["macTeamId"],
                f"{name}: the game's library validation requires its own signing identity for native extensions.",
            )

    toolchains = root / "Toolchains"
    config = {
        "engine": engine,
        "environment": local_environment(engine, toolchains, work),
        "gameTarget": sdk["gameTarget"],
        "mbt": sdk_build_tool(resources.parent, HOST) if logical["native"] else None,
        "project": project,
        "snapshot": snapshot,
        "toolchains": toolchains,
    }

    @contextmanager
    def cook_target(name):
        print(f"Building {name} locally.", flush=True)
        tool_config = dict(config)
        if matrix[name][0] == "Mac" and logical["native"]:
            minimum = sdk["macMinimums"][name]
            require(re.fullmatch(r"\d+(?:\.\d+){0,2}", minimum), f"{name}: invalid macOS deployment version.")
            tool_config["macMinimum"] = minimum
        with tempfile.TemporaryDirectory(prefix=name + "-", dir=work) as scratch:
            yield build_payload(root, name, matrix[name], releases[name], logical, tool_config, Path(scratch))

    size, sha = write_package(kind, releases, logical, cook_target, output)
    return {"size": size, "sha256": sha}


def main(argv: list[str]) -> int:
    """Run one Editor request and publish only a completed archive."""
    if len(argv) != 1:
        print("Use Package.py <request.json>.", file=sys.stderr)
        return 1
    request = Path(argv[0])
    result_file = request.parent / "Response.json"
    try:
        job = read_json(request)
        output = Path(job["output"])
        output.parent.mkdir(parents=True, exist_ok=True)
        partial = output.with_name(output.name + "." + request.parent.name + ".partial")
        require(not output.exists() and not output.is_symlink(), "Use a fresh output path.")
        with tempfile.TemporaryDirectory(dir=request.parent) as scratch:
            file = partial.open("x+b")
            try:
                with file:
                    result = package(job, Path(__file__).resolve().parent, Path(scratch), file)
                result_file.write_bytes(encode(result))
                if os.name == "nt":
                    os.rename(partial, output)
                else:
                    os.link(partial, output)
            finally:
                partial.unlink(missing_ok=True)
        return 0
    except Exception as exc:
        result_file.write_bytes(encode({"error": str(exc)}))
        print(exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
