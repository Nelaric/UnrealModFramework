# Copyright (c) 2026 Nelaric Contributors
"""Install verified, prebuilt TestSuite fixtures from the public fixture release."""

import hashlib
import json
import os
import re
import shutil
import stat
import tempfile
import time
from pathlib import Path, PurePosixPath
from urllib.request import urlopen
from zipfile import ZipFile

from development import is_digest, json_object, require, sha256

REPOSITORY = "Nelaric/UMFCITestMod"
MODS = {"ModA.mod", "ModB.mod", "ModC.mod"}
# The standalone fixture installer describes its pinned archive independently of Development CI.
TARGETS = {
    "windows-x64": ("x64", "Win64"),
    "windows-arm64": ("arm64", "Win64"),
    "linux-x64": ("x64", "Linux"),
    "linux-arm64": ("arm64", "LinuxArm64"),
}
MANIFEST_LIMIT = 1 << 20
ASSET_LIMIT = 100_000_000
STAGE_LIMIT = 8 << 30
CHUNK = 1 << 20


def read_manifest(url, expected_hash):
    require(is_digest(expected_hash), "Set the verified fixture manifest SHA-256 in .github/test-mod-release.json.")
    with urlopen(f"{url}/fixtures.json", timeout=45) as stream:
        payload = stream.read(MANIFEST_LIMIT + 1)
    require(
        len(payload) <= MANIFEST_LIMIT and hashlib.sha256(payload).hexdigest() == expected_hash,
        "The fixture release manifest failed its SHA-256 verification.",
    )
    document = json.loads(payload)
    require(
        document["schemaVersion"] == 1 and set(document["targets"]) == set(TARGETS) and set(document["mods"]) == MODS,
        "The fixture release must contain the complete Windows/Linux matrix and ModA, ModB, ModC.",
    )
    return document


def download(url, name, entry, output):
    size, expected_hash = entry["size"], entry["sha256"]
    require(
        type(size) is int and 0 < size <= ASSET_LIMIT and is_digest(expected_hash),
        f"Invalid release asset size or SHA-256 for {name}.",
    )
    digest = hashlib.sha256()
    remaining = size
    with urlopen(f"{url}/{name}", timeout=45) as stream:
        while remaining:
            data = stream.read(min(remaining, CHUNK))
            require(data, f"The fixture release asset {name} is truncated.")
            output.write(data)
            digest.update(data)
            remaining -= len(data)
        require(
            not stream.read(1) and digest.hexdigest() == expected_hash,
            f"The fixture release asset {name} failed its SHA-256 verification.",
        )


def unpack_fixture(path, destination, roots, description, files=()):
    """Extract bounded, allowlisted fixture paths into caller-owned staging.

    A failure can leave partial files in the staging directory. The caller
    owns cleanup and publishes the directory only after verification.
    """
    with ZipFile(path) as archive:
        entries = archive.infolist()
        require(
            len(entries) <= 65_536 and sum(entry.file_size for entry in entries) <= STAGE_LIMIT,
            f"The {description} exceeds the unpacked fixture limits.",
        )
        for entry in entries:
            name = entry.filename.removesuffix("/")
            relative = PurePosixPath(name)
            require(
                entry.filename == entry.orig_filename
                and relative.parts
                and relative.as_posix() == name
                and not relative.is_absolute()
                and ".." not in relative.parts
                and ":" not in name
                and "\\" not in name
                and (relative.parts[0] in roots or name in files),
                f"Invalid {description} entry {entry.filename!r}.",
            )
            output = destination.joinpath(*relative.parts)
            require(
                output.resolve().is_relative_to(destination), f"{description} entry escapes the fixture root: {name}."
            )
            mode = entry.external_attr >> 16
            require(
                stat.S_IFMT(mode) in (0, stat.S_IFREG, stat.S_IFDIR) and not stat.S_ISLNK(mode),
                f"Unsupported Stage entry type for {name}.",
            )
            if entry.is_dir():
                output.mkdir(parents=True, exist_ok=True)
            else:
                output.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(entry) as source, output.open("xb") as destination_file:
                    shutil.copyfileobj(source, destination_file, CHUNK)
                output.chmod(0o755 if mode & 0o111 else 0o644)


def verify_stage(path, slug, backend="Pak"):
    architecture, platform = TARGETS[slug]
    registry = path / "AssetRegistry.bin"
    sidecars = list((path / "Stage").rglob("ModRuntimeRelease.json"))
    require(registry.is_file() and len(sidecars) == 1, "Expected one staged Game release and its base Asset Registry.")
    release = json_object(sidecars[0])
    require(
        release["format"] == "UMF.GameRelease" and release["schemaVersion"] == 2,
        "The Game Stage uses an unsupported release record.",
    )
    require(
        (release["targetPlatform"], release["targetArchitecture"], release["backend"], release["cookConfiguration"])
        == (platform, architecture, backend, "Development"),
        "The staged Game release differs from the CI target.",
    )
    require(sha256(registry) == release["baseRegistrySha256"], "The base Asset Registry differs from the Game release.")


def install_release(pin, slug, destination):
    """Stage a pinned Game release and native Mods at a new destination.

    The manifest hash comes from the checked-out fixture pin. Each asset
    must match its recorded byte count and hash before installation.
    """
    require(slug in TARGETS, f"No Game fixture release for {slug}.")
    tag = pin["tag"]
    require(
        re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,100}", tag) and ".." not in tag,
        "Invalid TestSuite fixture release tag.",
    )
    url = f"https://github.com/{REPOSITORY}/releases/download/{tag}"
    document = read_manifest(url, pin["manifestSha256"])
    parts = document["targets"][slug]
    require(isinstance(parts, list) and 1 <= len(parts) <= 96, "Invalid number of Game Stage release assets.")
    destination.parent.mkdir(parents=True, exist_ok=True)
    require(not destination.exists(), f"Expected an empty fixture destination for {slug}.")
    with tempfile.TemporaryDirectory(prefix="game-fixtures-", dir=destination.parent) as temporary:
        root = Path(temporary).resolve()
        archive = root / "stage.zip"
        with archive.open("xb") as file:
            for index, entry in enumerate(parts, 1):
                download(url, f"{slug}-stage.zip.{index:03d}", entry, file)
        incoming = root / "incoming"
        architecture, platform = TARGETS[slug]
        host = incoming / "Hosts" / platform / architecture
        host.mkdir(parents=True)
        unpack_fixture(archive, host, {"Stage"}, "Game Stage", {"AssetRegistry.bin"})
        verify_stage(host, slug)
        mods = incoming / "PrebuiltMods"
        mods.mkdir()
        published = {}
        for name in sorted(MODS):
            filename = name.removesuffix(".mod") + "-1.0.0.mod"
            entry = document["mods"][name]
            with (mods / filename).open("xb") as file:
                download(url, name, entry, file)
            published[filename] = entry["sha256"]
        (mods / "Assets.json").write_text(json.dumps(published, sort_keys=True) + "\n", encoding="utf-8")
        for attempt in range(4):
            try:
                incoming.rename(destination)
                break
            except PermissionError as error:
                if os.name != "nt" or error.winerror not in (5, 32, 33) or attempt == 3:
                    raise
                # Newly extracted binaries can be held open briefly on Windows.
                time.sleep(0.2 * (attempt + 1))
    print(f"Installed verified {slug} Game Stage and three native Mod fixtures from {tag}.", flush=True)
