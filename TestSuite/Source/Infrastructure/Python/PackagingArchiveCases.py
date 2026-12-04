# Copyright (c) 2026 Nelaric Contributors
"""Exercise v5 reader failures and target selection against real staged Game targets."""

import json
import re
import shutil
from copy import deepcopy
from dataclasses import replace
from pathlib import Path

from .BuildEvidence import sha256
from .PackageCases import candidates
from .Packaged import execute_game
from .PackagingInputs import game_executable, packaged_fixture, stage_dir, staged_release
from .PackagingV5 import CHUNK, HEADER, PUBLISHED_TARGETS, Archive, SigningIdentity, digest, encode, profile
from .TestContext import TestContext, expect_equal, not_run, output_of, read_json, require, run

PROBE = "Nelaric.TestSuite.Packaged.ReliabilityTests.Game.Packages."
HEADER_ERROR = ("InvalidArchive", "Expected a complete signed UMFMOD v5 archive")
INDEX_ERROR = ("InvalidArchive", "Invalid target payload index")
PROFILE_ERROR = ("InvalidArchive", "Missing or invalid cook profile")
ORDER_ERROR = ("InvalidArchive", "Target payloads are duplicated or out of order")
TARGET_ERROR = ("InvalidArchive", "The cook profile declares an unsupported target")
RANGE_ERROR = ("InvalidArchive", "invalid path or payload range")
NATIVE_ERROR = ("Incompatible", "Native image differs from its declared target")

ERRORS = {
    "InvalidArchiveHeader": HEADER_ERROR,
    "TruncatedArchive": HEADER_ERROR,
    "UnsupportedArchiveVersion": HEADER_ERROR,
    "OversizedIndex": HEADER_ERROR,
    "OversizedManifest": HEADER_ERROR,
    "OutOfBoundsOffset": HEADER_ERROR,
    "MalformedIndex": INDEX_ERROR,
    "MalformedManifest": INDEX_ERROR,
    "InvalidManifest": ("InvalidArchive", "Invalid shared Mod identity"),
    "InvalidPackageRoot": ("InvalidArchive", "Invalid shared Mod identity"),
    "DuplicateTarget": ORDER_ERROR,
    "ConflictingTargets": ORDER_ERROR,
    "InvalidCookProfile": PROFILE_ERROR,
    "IncompatibleEngine": PROFILE_ERROR,
    "IncompatiblePlatform": TARGET_ERROR,
    "IncompatibleArchitecture": TARGET_ERROR,
    "InvalidTargetCombination": TARGET_ERROR,
    "TargetModVersion": PROFILE_ERROR,
    "TargetModIdentity": PROFILE_ERROR,
    "IncompatibleBaseRelease": ("Incompatible", "The release differs in baseReleaseVersion"),
    "IncompatibleSdkContract": ("Incompatible", "The release differs in sdkContractSha256"),
    "IncompatibleNativeABI": ("Incompatible", "The release differs in nativeABIHash"),
    "MismatchedCookInputs": ("Incompatible", "The cook inputs do not match the installed Game release"),
    "IncompatibleContract": ("Incompatible", "incompatible extension"),
    "ForeignNativeFormat": NATIVE_ERROR,
    "WrongNativeArchitecture": NATIVE_ERROR,
    "InvalidIndex": RANGE_ERROR,
    "InvalidFileSize": RANGE_ERROR,
    "DuplicateFileRange": RANGE_ERROR,
    "PathTraversal": RANGE_ERROR,
    "ForeignPackageRoot": ("InvalidArchive", "outside the mod content root"),
    "MissingTargetPayload": ("InvalidArchive", "invalid entry count"),
    "ExcessiveTargetEntries": ("InvalidArchive", "invalid entry count"),
    "UnindexedPayload": ("InvalidArchive", "target index does not cover all payload bytes"),
    "InvalidPayloadDigest": ("IntegrityFailure", "Invalid payload for"),
    "InvalidNonHostPayload": ("IntegrityFailure", "Invalid payload for"),
    "InvalidHostContainer": ("InvalidContainer", "A Pak is invalid, encrypted, or uses a patch mount"),
    "WrongPublisherSignature": ("Untrusted", "publisher signature on this package is invalid"),
    "UntrustedArchive": ("Untrusted", "package digest was not approved"),
    "CorruptedCache": ("CacheFailure", "existing mod cache differs"),
    "CacheExtractionFailure": ("CacheFailure", "mod cache root could not be prepared"),
}


def target_index(context, archive):
    return next(
        index
        for index, target in enumerate(PUBLISHED_TARGETS[archive.kind])
        if (target.platform, target.architecture) == (context.platform, context.architecture)
    )


def prepare_archive_game(context):
    executable = game_executable(context, "Pak")
    source = packaged_fixture(context, "ModA")
    original = stage_dir(context, "Pak")
    destination = context.run_dir / "ArchiveGame"
    shutil.copytree(original, destination, symlinks=True)
    signer = SigningIdentity(context.run_dir / "ArchiveSigning")
    sidecar = staged_release(destination)
    release = read_json(sidecar)
    archive = Archive.read(source)
    expect_equal(
        archive.verify_targets()[f"{context.platform}-{context.architecture}"],
        release,
        "The positive control matches the unmodified published Game",
    )
    release["buildPublicKey"] = signer.public_key
    sidecar.write_bytes(encode(release))
    if context.platform == "Mac" and sidecar.parent.name == "Resources":
        app = sidecar.parents[2]
        output_of(run(["codesign", "--force", "--sign", "-", app]), "Sign the private archive-test app copy")
    for group in archive.groups:
        profile(group, release={"buildPublicKey": signer.public_key})
    archive.write(destination / "Control.mod", signer)
    expect_equal((destination / executable.relative_to(original)).is_file(), True, "Private test executable")


def replace_native(archive, host, case):
    targets = PUBLISHED_TARGETS[archive.kind]
    row = targets[host]
    donor = next(
        (
            index
            for index, other in enumerate(targets)
            if (
                row.library != other.library
                if case == "ForeignNativeFormat"
                else row.library == other.library and row.architecture != other.architecture
            )
        ),
        None,
    )
    if donor is None:
        not_run(f"The published fixture provides no native comparison payload for {case} on {row.name}.")
    index = next(i for i, entry in enumerate(archive.groups[host]["entries"]) if entry["path"].startswith("Native/"))
    other = next(i for i, entry in enumerate(archive.groups[donor]["entries"]) if entry["path"].startswith("Native/"))
    payload = archive.payloads[donor][other]
    archive.payloads[host][index] = payload
    archive.groups[host]["entries"][index].update(size=payload.size, sha256=payload.sha256())


def create_mutation(case, source, dest, signer, host, missing):
    if case == "TruncatedArchive":
        with source.open("rb") as stream:
            dest.write_bytes(stream.read(HEADER.size - 1))
        return
    archive = Archive.read(source)
    targets = PUBLISHED_TARGETS[archive.kind]
    group = archive.groups[host]
    entry = group["entries"][0]
    options = {}
    release_fields = {
        "IncompatibleEngine": {"engineVersion": "different-engine"},
        "IncompatiblePlatform": {"targetPlatform": "Unsupported"},
        "IncompatibleArchitecture": {"targetArchitecture": "Unsupported"},
        "InvalidTargetCombination": {"targetPlatform": "Linux", "targetArchitecture": "arm64"},
        "IncompatibleBaseRelease": {"baseReleaseVersion": "different-release"},
        "IncompatibleSdkContract": {"sdkContractSha256": digest(b"different SDK")},
        "IncompatibleNativeABI": {"nativeABIHash": digest(b"different ABI")},
        "MismatchedCookInputs": {"cookInputsHash": digest(b"different cook inputs")},
    }
    if case in release_fields:
        profile(group, release=release_fields[case])
    elif case == "InvalidArchiveHeader":
        options["magic"] = b"FIXTURE!"
    elif case == "UnsupportedArchiveVersion":
        options["major"] = 4
    elif case == "MalformedIndex":
        options["index_bytes"] = b"{"
    elif case == "MalformedManifest":
        archive.manifest = b"{"
    elif case in {"InvalidManifest", "InvalidPackageRoot", "IncompatibleContract"}:
        manifest = json.loads(archive.manifest)
        if case == "InvalidManifest":
            manifest["modId"] = ""
        elif case == "InvalidPackageRoot":
            manifest["packageRoot"] = "/AnotherMod/"
        else:
            manifest["extensions"]["contracts"][0]["signature"] = digest(b"different extension definition")
        archive.manifest = encode(manifest)
        for row in archive.groups:
            profile(row, manifest=archive.manifest)
    elif case in {"MissingTargets", "MissingHostTarget"}:
        removed = {targets[host].name} if case == "MissingHostTarget" else set(missing)
        archive.groups = [
            row for target, row in zip(targets, archive.groups, strict=True) if target.name not in removed
        ]
        archive.payloads = [
            row for target, row in zip(targets, archive.payloads, strict=True) if target.name not in removed
        ]
        archive.kind = 0
    elif case in {"DuplicateTarget", "ConflictingTargets"}:
        donor, position = (1, 0) if host == 0 else (0, 1)
        archive.groups[position] = deepcopy(archive.groups[donor])
        archive.payloads[position] = list(archive.payloads[donor])
        if case == "ConflictingTargets":
            profile(archive.groups[position], release={"cookInputsHash": digest(b"conflicting target inputs")})
    elif case == "InvalidCookProfile":
        group["cookProfileId"] = digest(b"unrelated profile")
    elif case in {"TargetModIdentity", "TargetModVersion"}:
        other = json.loads(archive.manifest)
        if case == "TargetModIdentity":
            other["modId"] = "other"
        else:
            other["version"] = "2.0.0"
        profile(group, manifest=encode(other))
    elif case in {"ForeignNativeFormat", "WrongNativeArchitecture"}:
        replace_native(archive, host, case)
    elif case == "InvalidIndex":
        entry["offset"] = HEADER.size  # An entry may not declare a physical range, overlapping or otherwise.
    elif case == "DuplicateFileRange":
        group["entries"].insert(1, deepcopy(entry))
        archive.payloads[host].insert(1, archive.payloads[host][0])
    elif case == "InvalidFileSize":
        entry["size"] = 64 * 1024 * CHUNK + 1
    elif case == "PathTraversal":
        entry["path"] = "../Fixture.pak"
    elif case == "ForeignPackageRoot":
        path, count = re.subn(r"/moda/content/", "/Other/Content/", entry["path"], count=1, flags=re.IGNORECASE)
        expect_equal(count, 1, "A positive Pak entry names the ModA content root")
        entry["path"] = path
    elif case == "MissingTargetPayload":
        group["entries"].clear()
        archive.payloads[host].clear()
    elif case == "ExcessiveTargetEntries":
        group["entries"] = [entry] * 65537
    elif case == "UnindexedPayload":
        archive.payloads[-1].append(b"unindexed fixture byte")
    elif case in {"InvalidPayloadDigest", "InvalidNonHostPayload"}:
        index = host if case == "InvalidPayloadDigest" else (host + 1) % len(targets)
        archive.payloads[index][0] = replace(archive.payloads[index][0], flip_first_byte=True)
    elif case == "InvalidHostContainer":
        index = next(i for i, row in enumerate(group["entries"]) if row["path"].endswith(".pak"))
        payload = b"TestSuite invalid Pak fixture"
        archive.payloads[host][index] = payload
        group["entries"][index].update(size=len(payload), sha256=digest(payload))
    elif case == "WrongPublisherSignature":
        options["bad_signature"] = True
    else:
        require(
            case in {"OversizedManifest", "OversizedIndex", "OutOfBoundsOffset"}, f"Unknown archive mutation {case}"
        )
    archive.write(dest, signer, **options)
    if case in {"OversizedManifest", "OversizedIndex", "OutOfBoundsOffset"}:
        with dest.open("r+b") as stream:
            fields = list(HEADER.unpack(stream.read(HEADER.size)))
            field, value = {
                "OversizedManifest": (5, CHUNK + 1),
                "OversizedIndex": (7, 64 * CHUNK + 1),
                "OutOfBoundsOffset": (6, fields[8] + 1),
            }[case]
            fields[field] = value
            stream.seek(0)
            stream.write(HEADER.pack(*fields))


def expect_archive_case(script, *, case=None, missing=()):
    context = TestContext()
    name = case or Path(script).stem
    if name == "ResourceLimit":
        executable = game_executable(context, "Pak")
        folder, env = candidates(Path.cwd().resolve(), {"ModA": packaged_fixture(context, "ModA")})
        for i in range(128):
            (folder / f"candidate{i:03}.mod").touch()
        execute_game(context, script, executable, env)
        return
    context.require_stage("ArchiveGame")
    work = Path.cwd().resolve()
    stage = context.run_dir / "ArchiveGame"
    exe = stage / (stage / "Executable.txt").read_text(encoding="utf-8")
    control = stage / "Control.mod"
    signer = SigningIdentity(context.run_dir / "ArchiveSigning", existing=True)
    archive = Archive.read(control)
    selected = target_index(context, archive)
    targets = PUBLISHED_TARGETS[archive.kind]
    target = targets[selected]
    variant = work / "Variant.mod"
    if name in {"UntrustedArchive", "CorruptedCache", "CacheExtractionFailure"}:
        variant = control
    else:
        create_mutation(name, control, variant, signer, selected, missing)
    _, env = candidates(work, {"ModA": variant})
    if name == "MissingTargets" and target.name not in missing:
        record = work / "cache-root.txt"
        env.update(UMF_TEST_CACHE_ROOT_FILE=str(record), UMF_TEST_EXERCISE_HOOK="1")
        execute_game(context, script, exe, env, automation=PROBE + "PackageProbe")
        verify_host_cache(work, record, variant, target, archive.groups[selected], False)
        return
    if name in {"MissingTargets", "MissingHostTarget"}:
        error, detail = (
            "Incompatible",
            f"No target payload for the current host {target.platform}/{target.architecture}.",
        )
    else:
        error, detail = ERRORS[name]
    if name in {"InvalidPayloadDigest", "InvalidNonHostPayload"}:
        bad = targets[selected if name == "InvalidPayloadDigest" else (selected + 1) % len(targets)]
        detail = f"Invalid payload for {bad.platform}/{bad.architecture}"
    env.update(
        UMF_TEST_CONTROL=str(control),
        UMF_TEST_CONTROL_SHA=sha256(control),
        UMF_TEST_LOAD_ERROR=error,
        UMF_TEST_LOAD_DETAIL=detail,
        UMF_TEST_DENY_DIGEST="1" if name == "UntrustedArchive" else "0",
        UMF_TEST_CACHE_FAULT={"CorruptedCache": "WrongTarget", "CacheExtractionFailure": "Blocked"}.get(name, ""),
        UMF_TEST_CACHE_LEAF=f"{env['UMF_TEST_HASH_MODA']}-{target.architecture}-{target.cook}",
    )
    if name == "CorruptedCache":
        replace_native(archive, selected, "WrongNativeArchitecture")
        poison = work / "Poison"
        for entry, payload in zip(archive.groups[selected]["entries"], archive.payloads[selected], strict=True):
            path = (poison / entry["path"]).resolve()
            require(path.is_relative_to(poison), "Invalid private cache fixture path")
            path.parent.mkdir(parents=True, exist_ok=True)
            with path.open("xb") as output:
                payload.write(output)
        env["UMF_TEST_CACHE_POISON"] = str(poison)
    execute_game(context, script, exe, env, automation=PROBE + "ArchiveProbe")


def verify_host_cache(work, record, package, target, group, pending):
    cache = Path(record.read_text(encoding="utf-8-sig")).resolve(strict=True)
    require(cache.is_relative_to(work), "Cache inspection must stay inside the isolated case")
    leaf = cache / f"{sha256(package)}-{target.architecture}-{target.cook}"
    expected = {entry["path"]: entry["sha256"] for entry in group["entries"]}
    actual = {file.relative_to(leaf).as_posix(): sha256(file) for file in leaf.rglob("*") if file.is_file()}
    expect_equal(actual, expected, "Cache contains exactly the host payload, including the host native image")
    expected_leaves = {leaf.name, ".pending-fixture"} if pending else {leaf.name}
    expect_equal({path.name for path in cache.iterdir()}, expected_leaves, "No foreign target cache was prepared")
    return leaf, expected


def expect_selected_payload(script, mod, backend="Pak", *, pending=False):
    context = TestContext()
    executable = game_executable(context, backend)
    package = packaged_fixture(context, mod, backend)
    archive = Archive.read(package)
    selected = target_index(context, archive)
    target = PUBLISHED_TARGETS[archive.kind][selected]
    actual_release = read_json(staged_release(stage_dir(context, backend)))
    expect_equal(archive.verify_targets()[target.name], actual_release, "Exact installed target release")
    work = Path.cwd().resolve()
    _, env = candidates(work, {mod: package})
    record = work / "cache-root.txt"
    env.update(
        UMF_TEST_CACHE_ROOT_FILE=str(record),
        UMF_TEST_SEED_PENDING="1" if pending else "0",
        UMF_TEST_EXERCISE_HOOK="1" if mod == "ModA" else "0",
        UMF_TEST_LOADED_ASSET="/ContentOnly/DA_Content.DA_Content" if mod == "ContentOnly" else "",
    )
    execute_game(context, script, executable, env, automation=PROBE + "PackageProbe")
    leaf, expected = verify_host_cache(work, record, package, target, archive.groups[selected], pending)
    if pending:
        require((leaf.parent / ".pending-fixture/unfinished").is_file(), "The interrupted data was never promoted")
        return
    times = {path: (leaf / path).stat().st_mtime_ns for path in expected}
    execute_game(context, script, executable, env, automation=PROBE + "PackageProbe", report_name="Reuse")
    expect_equal(
        {path: (leaf / path).stat().st_mtime_ns for path in expected}, times, "Verified cache reused in a new Game"
    )
    print(f"Mounted {mod} on {target.name} ({backend}), complete archive SHA-256 {sha256(package)}")
