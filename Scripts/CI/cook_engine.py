# Copyright (c) 2026 Nelaric Contributors
"""Install one verified UE 5.6.1 Cook engine from the private UMFCI release."""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import stat
import tarfile
import tempfile
import time
from http.client import IncompleteRead
from pathlib import Path, PurePosixPath
from urllib.error import HTTPError
from zipfile import ZipFile

from development import ENGINE_VERSION, UMFCI_REPOSITORY, api, is_digest, open_api, require
from native_ubt import UBT_PATCH, UBT_PROJECT, UBT_SOURCE_ASSET, install_ubt_sources

UMFCI_API = f"/repos/{UMFCI_REPOSITORY}"
CHUNK = 4 * 1024 * 1024
# The publisher splits the two ZIPs by byte count, without additional archive headers.
ARCHIVES = {
    "windows-x64": ("UE_Windows_x86_64.zip", "162bd413899385854937628c629394b427e8c4554e30ceba8390a1a04e69bfaa"),
    "linux-x64": ("UE_Linux_x86_64.zip", "37dac4d37fb3a09b8c928a7d58cfbe823d7246eea026ea06e8510a17a540c534"),
    "macos-arm64": ("UE_Mac_arm64.tar.zst", "a32d172bb55b727916a2028a1dec9a31523e0af836eefcded7b1b8881dcb048e"),
    "ios-arm64": (
        "UE_Mac_arm64_iOS_Development_r4.tar.zst",
        "444dd7d897d3303d9a13c7f82d34d79673507af3c8151e29e7a48afc1d3636d7",
    ),
}


def release_record(tag, token):
    require(token, "Set UMFCI_READ_TOKEN in the development-engine environment")
    require(api(UMFCI_API, token)["private"] is True, "The UE release must come from private UMFCI")
    try:
        release = api(f"{UMFCI_API}/releases/tags/{tag}", token)
    except HTTPError as error:
        if error.code != 404:
            raise
        raise ValueError(f"UMFCI {tag} is not published or is inaccessible to UMFCI_READ_TOKEN") from error
    require(
        release["tag_name"] == tag
        and release["published_at"]
        and not release["draft"]
        and not release["prerelease"]
        and release.get("immutable") is True,
        f"Expected the published, immutable UMFCI {tag} release",
    )
    return {
        "id": release["id"],
        "assets": {
            asset["name"]: {field: asset[field] for field in ("id", "size", "digest")}
            for asset in release["assets"]
            if asset["state"] == "uploaded"
        },
    }


def open_asset(asset, token):
    return open_api(
        f"{UMFCI_API}/releases/assets/{asset['id']}",
        token,
        accept="application/octet-stream",
        timeout=180,
    )


def read_metadata(asset, token):
    with open_asset(asset, token) as response:
        raw = response.read(65537)
    require(len(raw) == asset["size"] <= 65536, "Invalid engine metadata length")
    require(asset["digest"] == "sha256:" + hashlib.sha256(raw).hexdigest(), "Invalid engine metadata digest")
    return raw.decode("utf-8-sig")


def read_checksums(asset, token):
    sums = {}
    for line in read_metadata(asset, token).splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        digest, name = line.split(maxsplit=1)
        name = name.removeprefix("*").removeprefix("./")
        require(is_digest(digest.lower()) and name not in sums, "Invalid SHA256SUMS entry")
        sums[name] = digest.lower()
    return sums


def ios_checksums(assets, token):
    """The iOS release describes the complete Mac SDK in a per-archive manifest."""
    name, expected = ARCHIVES["ios-arm64"]
    manifest_name = name.removesuffix(".tar.zst") + ".json"
    require(manifest_name in assets, f"Missing iOS engine manifest {manifest_name}")
    manifest = json.loads(read_metadata(assets[manifest_name], token))
    require(
        manifest["ue_version"] == ENGINE_VERSION
        and manifest["base_sdk_sha256"] == ARCHIVES["macos-arm64"][1]
        and manifest["archive_sha256"] == expected
        and manifest["bytes"] == assets[name]["size"]
        and manifest["game"]["receipt"] == "Engine/Binaries/IOS/UnrealGame.target",
        f"Unexpected iPhoneOS Development SDK metadata in {manifest_name}",
    )
    return {name: expected}


def append_part(stream, name, asset, digest, token):
    require(asset["size"] > 0 and asset["digest"] == f"sha256:{digest}", f"Release digest mismatch for {name}")
    offset = stream.tell()
    for attempt in range(3):
        stream.seek(offset)
        stream.truncate()
        checksum = hashlib.sha256()
        print(f"Downloading {name} ({asset['size']} bytes)", flush=True)
        try:
            with open_asset(asset, token) as response:
                while block := response.read(CHUNK):
                    stream.write(block)
                    checksum.update(block)
            if stream.tell() - offset != asset["size"]:
                raise OSError(f"Incomplete download: {name}")
            require(checksum.hexdigest() == digest, f"Downloaded {name} failed SHA-256")
            return
        except (OSError, IncompleteRead):
            if attempt == 2:
                raise
            time.sleep(3 * (attempt + 1))


def unpack_zip(source, root):
    links = []
    with ZipFile(source) as archive:
        for entry in archive.infolist():
            name = PurePosixPath(entry.filename.replace("\\", "/"))
            require(not name.is_absolute() and ".." not in name.parts and ":" not in str(name), f"Unsafe path: {name}")
            output = root / name
            if entry.is_dir() or entry.filename.endswith("\\"):
                output.mkdir(parents=True, exist_ok=True)
                continue
            output.parent.mkdir(parents=True, exist_ok=True)
            mode = entry.external_attr >> 16
            if stat.S_ISLNK(mode):
                require(entry.file_size < 4096, f"Invalid symlink: {name}")
                links.append((output, archive.read(entry).decode("utf-8")))
                continue
            with archive.open(entry) as data, output.open("xb") as target:
                shutil.copyfileobj(data, target, CHUNK)
            if os.name == "posix" and (mode & 0o111 or name.suffix == ".sh"):
                output.chmod(0o755)
    # Do not write through a symlink while extracting a later file.
    for path, link in links:
        require(not Path(link).is_absolute() and (path.parent / link).resolve().is_relative_to(root), "Unsafe UE link")
        path.symlink_to(link)


def install_engine(source, archive_key, release, destination, token):
    import zstandard

    assets = release["assets"]
    name, expected = ARCHIVES[archive_key]
    parts = [name + ".001", name + ".002"] if name.endswith(".zip") else [name]
    for part in parts:
        require(part in assets, f"Missing UMFCI Cook engine asset {part}")
    if archive_key == "ios-arm64":
        sums = ios_checksums(assets, token)
    else:
        require("SHA256SUMS" in assets, "Missing UMFCI Cook engine asset SHA256SUMS")
        sums = read_checksums(assets["SHA256SUMS"], token)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
        root = Path(temporary)
        with (root / name).open("x+b") as stream:
            for part in parts:
                append_part(stream, part, assets[part], sums[part], token)
            stream.seek(0)
            require(hashlib.file_digest(stream, "sha256").hexdigest() == expected, f"Invalid complete archive {name}")
            stream.seek(0)
            print(f"Extracting verified {name}", flush=True)
            tree = root / "unpacked"
            tree.mkdir()
            if name.endswith(".zip"):
                unpack_zip(stream, tree)
            else:
                with zstandard.ZstdDecompressor().stream_reader(stream) as data:
                    with tarfile.open(fileobj=data, mode="r|") as tar:
                        tar.extractall(tree, filter="data")
        roots = [d for d in [tree, *tree.iterdir()] if (d / "Engine/Build/Build.version").is_file()]
        require(len(roots) == 1 and not roots[0].is_symlink(), f"Missing unique UE installation root in {name}")
        roots[0].rename(destination)

    if (source / UBT_PATCH).is_file() and not (destination / UBT_PROJECT).is_file():
        # The Cook release carries engine binaries. The same UE 5.6.1 source archive supplies the UBT extension.
        asset = release_record("v1.0.1", token)["assets"][UBT_SOURCE_ASSET]
        with open_asset(asset, token) as archive:
            install_ubt_sources(destination, archive, asset)
