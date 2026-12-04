# Copyright (c) 2026 Nelaric Contributors
"""Prepare verified Game stages and Mod packages from a test release."""

import json
import os
import platform
import shutil
from pathlib import Path

from .BuildEvidence import require_binary, sha256
from .PackagingV5 import Archive, digest, encode, verify_signature
from .TestContext import expect_equal, read_json, require

BACKENDS = ("Pak", "IoStore")


def inputs(context, backend):
    require(backend in BACKENDS, f"Unknown test release backend {backend}")
    root = Path(os.environ.get("UMF_TEST_PACKAGING_ROOT", context.root / "TestMods/Packages"))
    return (context.root.parent / root).resolve() / backend


def stage_dir(context, backend):
    return context.run_dir / ("PackagedGame" if backend == "Pak" else "IoStoreGame")


def game_executable(context, backend):
    stage = stage_dir(context, backend)
    context.require_stage(stage.name)
    return stage / (stage / "Executable.txt").read_text(encoding="utf-8")


def staged_release(stage):
    records = list(stage.rglob("ModRuntimeRelease.json"))
    require(len(records) == 1, f"Expected one ModRuntimeRelease.json from the Game cook in {stage}: {records}")
    return records[0]


def stage_game(context, backend):
    source = inputs(context, backend) / "Hosts" / context.platform / context.architecture
    stage, registry = source / "Stage", source / "AssetRegistry.bin"
    require(
        stage.is_dir() and registry.is_file(),
        f"Missing the {backend} Game stage and its base Asset Registry for "
        f"{context.platform}/{context.architecture}: {source}",
    )
    native_platform = {"Windows": "Win64", "Linux": "Linux", "Darwin": "Mac"}[platform.system()]
    native_arch = {"x86_64": "x64", "amd64": "x64", "arm64": "arm64", "aarch64": "arm64"}.get(
        platform.machine().lower()
    )
    if native_platform == "Linux" and native_arch == "arm64":
        native_platform = "LinuxArm64"
    expect_equal((context.platform, context.architecture), (native_platform, native_arch), "Run on the native target")
    src_stage = (source / "Stage").resolve()
    sidecar = staged_release(src_stage)
    release = read_json(sidecar)
    for key, value in {
        "format": "UMF.GameRelease",
        "schemaVersion": 2,
        "targetPlatform": context.platform,
        "targetArchitecture": context.architecture,
        "cookConfiguration": context.configuration,
        "backend": backend,
        "baseRegistrySha256": sha256(source / "AssetRegistry.bin"),
    }.items():
        expect_equal(release.get(key), value, f"Cooked Game release {key}")
    binaries = sidecar.parent
    if context.platform == "Mac" and binaries.name == "Resources":
        binaries = binaries.parent / "MacOS"
    executable_name = "TestSuite"
    if os.name == "nt":
        executable_name += "arm64.exe" if context.architecture == "arm64" else ".exe"
    executable = binaries / executable_name
    require(
        executable.is_file() and executable.resolve().is_relative_to(src_stage), f"Missing staged Game: {executable}"
    )
    require_binary(context, executable, "Executable")
    dest = stage_dir(context, backend)
    # The monolithic Game and the staged, cooked plugin descriptors come from the same link.
    shutil.copytree(src_stage, dest, symlinks=True, ignore=shutil.ignore_patterns("Mods", "ModCache", "Saved"))
    (dest / "Executable.txt").write_text(executable.relative_to(src_stage).as_posix(), encoding="utf-8")


def package_path(context, backend, name):
    return context.run_dir / f"ModFixture-{backend}-{name}" / f"{name}-1.0.0.mod"


def packaged_fixture(context, name, backend="Pak"):
    archive = package_path(context, backend, name)
    context.require_stage(archive.parent.name)
    require(archive.is_file(), f"Successful preparation did not publish {archive.name}")
    return archive


def verify_package(archive, name, backend, work):
    parsed = Archive.read(archive)
    releases = parsed.verify_targets()
    manifest = json.loads(parsed.manifest)
    expect_equal(
        (manifest["modId"], manifest["version"], manifest["pluginName"]),
        (name.lower(), "1.0.0", name),
        "Published test Mod identity",
    )
    expect_equal({release["backend"] for release in releases.values()}, {backend}, "Published container backend")
    keys = {release["buildPublicKey"] for release in releases.values()}
    require(len(keys) == 1, "The package mixes publishers")
    verify_signature(archive, next(iter(keys)), work / "Signature")
    parsed.verify_payloads()


def fixture_fingerprint(context, name):
    root = context.root / "TestMods/Source"
    files = [root / "AuthorAssets.py", *(path for path in (root / name).rglob("*") if path.is_file())]
    return digest(encode({path.relative_to(root).as_posix(): sha256(path) for path in files}))


def prepare_mod(context, backend, name):
    output = package_path(context, backend, name)
    root = inputs(context, backend)
    published = root / "PrebuiltMods" / output.name
    if published.is_file():
        evidence = read_json(published.parent / "Assets.json")
        expected = evidence.get(output.name)
    else:
        published = root / "Mods" / output.name
        require(published.is_file(), f"Missing verified {backend} fixture package {name}: {published}")
        evidence = read_json(published.with_suffix(".json"))
        expect_equal(
            evidence.get("fixtureSourceSha256"), fixture_fingerprint(context, name), "Cached fixture source identity"
        )
        expected = evidence.get("archiveSha256")
    output.parent.mkdir()
    shutil.copy2(published, output)
    expect_equal(sha256(output), expected, "Fixture whole-archive digest")
    verify_package(output, name, backend, output.parent)
