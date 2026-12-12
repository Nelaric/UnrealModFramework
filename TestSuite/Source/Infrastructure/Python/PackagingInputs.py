# Copyright (c) 2026 Nelaric Contributors
"""Prepare verified Game stages and Mod packages from a test release."""

import json
import os
import platform
import shutil
import tempfile
from pathlib import Path

from .BuildEvidence import HostArtifacts, require_binary, sha256
from .PackagingArchive import PUBLISHED_TARGETS, Archive, digest, encode, profile
from .TestContext import expect_equal, output_of, read_json, require, run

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


def fixture_release(context, release):
    """Project the pinned cook metadata onto the release consumed by the current TestSuite host."""
    expect_equal((release["format"], release["schemaVersion"]), ("UMF.GameRelease", 2), "Pinned Game release")
    # TestSuite has no configured ProjectID, so the host uses its lowercase project name.
    return {**release, "schemaVersion": 0, "gameProjectId": context.project.stem.lower()}


def stage_game(context, backend):
    root = inputs(context, backend)
    source = root / "Hosts" / context.platform / context.architecture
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
    if (root / "PrebuiltMods").is_dir():
        release = fixture_release(context, release)
    for key, value in {
        "format": "UMF.GameRelease",
        "schemaVersion": 0,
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
    host = context.built_host()
    _, receipt = context.target_receipt(host)
    launch = context.product(host, receipt["Launch"])
    version = receipt["Version"]
    engine_version = f"{version['MajorVersion']}.{version['MinorVersion']}.{version['PatchVersion']}"
    # Release metadata appends the changelist and branch after the patch version.
    cooked_engine_version = release["engineVersion"].partition("-")[0]
    expect_equal(engine_version, cooked_engine_version, "Linked Game engine version for the pinned cooked content")
    require_binary(context, launch, "Executable")
    dest = stage_dir(context, backend)
    # Reuse the matching cooked content and run the Game linked for this test candidate.
    shutil.copytree(src_stage, dest, symlinks=True, ignore=shutil.ignore_patterns("Mods", "ModCache", "Saved"))
    relative = executable.relative_to(src_stage)
    staged_executable = dest / relative
    require(
        staged_executable.parent.resolve().is_relative_to(dest.resolve()), "The staged Game path leaves the fixture."
    )
    staged_executable.unlink()
    shutil.copy2(launch, staged_executable)
    staged_sidecar = dest / sidecar.relative_to(src_stage)
    require(staged_sidecar.resolve().is_relative_to(dest.resolve()), "The staged release leaves the fixture.")
    staged_sidecar.write_bytes(encode(release))
    (dest / "Executable.txt").write_text(relative.as_posix(), encoding="utf-8")


def package_path(context, backend, name):
    return context.run_dir / f"ModFixture-{backend}-{name}" / f"{name}-1.0.0.mod"


def packaged_fixture(context, name, backend="Pak"):
    archive = package_path(context, backend, name)
    context.require_stage(archive.parent.name)
    require(archive.is_file(), f"Successful preparation did not publish {archive.name}")
    return archive


def verify_package(archive, name, backend):
    parsed = Archive.read(archive)
    releases = parsed.verify_targets()
    manifest = json.loads(parsed.manifest)
    expect_equal(
        (manifest["modId"], manifest["version"], manifest["pluginName"]),
        (name.lower(), "1.0.0", name),
        "Published test Mod identity",
    )
    expect_equal({release["backend"] for release in releases.values()}, {backend}, "Published container backend")
    parsed.verify_payloads()


def fixture_fingerprint(context, name):
    root = context.root / "TestMods/Source"
    files = [root / "AuthorAssets.py", *(path for path in (root / name).rglob("*") if path.is_file())]
    return digest(encode({path.relative_to(root).as_posix(): sha256(path) for path in files}))


def build_extension(context, name, target):
    sdk = HostArtifacts().output / "SDK/Public"
    source = context.root / "TestMods/Source"
    with tempfile.TemporaryDirectory(prefix="test-mod-", dir=context.run_dir) as directory:
        build = Path(directory)
        configure = [
            "cmake",
            "-S",
            source,
            "-B",
            build,
            "-DCMAKE_BUILD_TYPE=Release",
            f"-DMOD_NAME={name}",
            f"-DMOD_SDK={sdk.as_posix()}",
        ]
        if context.platform == "Win64":
            configure.extend(["-A", "ARM64" if context.architecture == "arm64" else "x64"])
        output_of(run(configure), f"Configure {name}")
        output_of(run(["cmake", "--build", build, "--config", "Release"]), f"Build {name}")
        image = build / f"Extension{target.library}"
        command = context.tool_command(
            "build",
            "inspect-extension",
            "--file",
            image,
            "--platform",
            context.platform,
            "--architecture",
            context.architecture,
        )
        inspection = json.loads(output_of(run(command), f"Check {name} native entry point"))
        payload = image.read_bytes()
        expect_equal(inspection, {"valid": True, "sha256": digest(payload)}, f"Verified {name} native payload")
        return payload


def import_pinned_mod(context, name, published):
    """Retain cooked content and foreign comparison images, rebuilding the loaded image for ABI v0."""
    archive = Archive.read(published, pinned=True)
    releases = archive.verify_targets()
    archive.verify_payloads()
    manifest = json.loads(archive.manifest)
    extensions = manifest["extensions"]
    expect_equal(
        (manifest["format"], manifest["schemaVersion"], extensions["schemaVersion"]),
        ("UMF.ModPackage", 5, 2),
        "Pinned Mod package",
    )
    expect_equal(manifest["pluginName"], name, "Pinned Mod name")
    manifest["schemaVersion"] = 0
    extensions["schemaVersion"] = 0
    manifest["sourceSha256"] = fixture_fingerprint(context, name)
    archive.manifest = encode(manifest)
    targets = PUBLISHED_TARGETS[archive.kind]
    for target, group in zip(targets, archive.groups, strict=True):
        release = fixture_release(context, releases[target.name])
        profile(group, release=release, manifest=archive.manifest)
    selected = archive.target_index(context.platform, context.architecture)
    target = targets[selected]
    entries = archive.groups[selected]["entries"]
    native = next(i for i, entry in enumerate(entries) if entry["path"] == f"Native/Extension{target.library}")
    payload = build_extension(context, name, target)
    entries[native].update(size=len(payload), sha256=digest(payload))
    archive.payloads[selected][native] = payload
    return archive


def prepare_mod(context, backend, name):
    output = package_path(context, backend, name)
    root = inputs(context, backend)
    published = root / "PrebuiltMods" / output.name
    pinned = published.is_file()
    if pinned:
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
    expect_equal(sha256(published), expected, "Published fixture whole-archive digest")
    archive = import_pinned_mod(context, name, published) if pinned else Archive.read(published)
    output.parent.mkdir()
    archive.write(output)
    verify_package(output, name, backend)
