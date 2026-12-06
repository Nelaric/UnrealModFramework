# Copyright (c) 2026 Nelaric Contributors
"""Target metadata and UMFMOD v5 assembly shared by SDK publishing and local packaging."""

import hashlib
import os
import re
from collections.abc import Callable
from contextlib import AbstractContextManager
from pathlib import Path
from typing import BinaryIO

from Submit import (
    HEADER,
    MAX_BYTES,
    MAX_FILES,
    MAX_INDEX,
    PACKAGE_KINDS,
    declaration,
    digest,
    encode,
    files,
    require,
    safe_path,
    source_inventory,
    transfer,
)

MATRIX = Path(__file__).with_name("ModPackageTargets.inl")
if not MATRIX.is_file():
    MATRIX = Path(__file__).resolve().parents[1] / "Source/Runtime/ModLoader/Private/ModPackageTargets.inl"
SHARED = (
    "baseReleaseVersion",
    "engineVersion",
    "sdkVersion",
)
SUFFIX = {"Pe": ".dll", "Elf": ".so", "MachO": ".dylib"}


def targets():
    result = {}
    for line in MATRIX.read_text(encoding="utf-8-sig").splitlines():
        if line and not line.startswith("//"):
            match = re.fullmatch(r"MOD_TARGET\((\w+), (\w+), (\w+), (\w+)\)", line)
            require(match, "Invalid private build matrix.")
            platform, arch, cook, fmt = match.groups()
            result[platform + "-" + arch] = platform, arch, cook, SUFFIX[fmt]
    require(len(result) == 6, "Incomplete v5 build matrix.")
    return result


def package_targets(kind):
    require(kind in PACKAGE_KINDS, "Unknown Mod package kind.")
    matrix = targets()
    if kind == "macos":
        matrix = {name: target for name, target in matrix.items() if target[0] == "Mac"}
        require(len(matrix) == 2, "Incomplete macOS build matrix.")
    elif kind == "windows-linux":
        matrix = {name: target for name, target in matrix.items() if target[0] in {"Win64", "Linux", "LinuxArm64"}}
        require(len(matrix) == 4, "Incomplete Windows/Linux build matrix.")
    return matrix


def check_release(name, game, common):
    platform, arch, cook, _ = targets()[name]
    require(
        game["format"] == "UMF.GameRelease"
        and game["schemaVersion"] == 2
        and (game["targetPlatform"], game["targetArchitecture"], game["cookPlatform"]) == (platform, arch, cook)
        and game["backend"] in ("Pak", "IoStore")
        and game["cookConfiguration"] in ("Shipping", "Development")
        and re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,127}", game["baseReleaseVersion"])
        and ".." not in game["baseReleaseVersion"],
        f"{name}: incompatible release data.",
    )
    team = game["macTeamId"]
    require(
        team == "" or (platform == "Mac" and re.fullmatch(r"[A-Z0-9]{10}", team)),
        f"{name}: invalid Apple signing team.",
    )
    for field in SHARED:
        if field in common:
            require(game[field] == common[field], f"{name}: mixed release or SDK ({field}).")


def manifest(mod, items, contract):
    name = mod["pluginName"]
    version = mod["version"]
    require(
        re.fullmatch(r"[A-Za-z][A-Za-z0-9_]{0,63}", name) and safe_path(name) not in {"game", "engine", "script"},
        "Invalid Mod namespace.",
    )
    require(
        len(version) <= 64 and re.fullmatch(r"(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*)){2}", version), "Invalid Mod version."
    )
    native = source_inventory(items)
    result = declaration(mod, items, native)
    if "extensions" in mod:
        extensions = mod["extensions"]
        for section, definitions, field, signature in (
            ("contracts", "extensions", "id", "signatureHash"),
            ("services", "types", "typeId", "serviceSignature"),
            ("provides", "types", "typeId", "serviceSignature"),
        ):
            signatures = {row["id"]: row.get(signature) for row in contract.get(definitions, [])}
            for entry in extensions.get(section, []):
                expected = signatures.get(entry[field])
                require(expected and expected == entry["signature"], f"SDK signature mismatch: {entry[field]}")
    if native:
        extensions = result.setdefault("extensions", {"schemaVersion": 2})
        require(extensions.get("schemaVersion") == 2, "Native source needs a schema 2 extension declaration.")
    require(len(encode(result)) <= 1 << 20, "The Mod declaration is too large.")
    return result


def profile(game, logical):
    data = encode({"release": game, "manifestSha256": digest(encode(logical))})
    return {"profile": data.decode("ascii"), "cookProfileId": digest(data)}


def validate_entries(entries: list[dict], name: str, game: dict, logical: dict) -> None:
    require(entries, "No staged payload files.")
    _, _, cook, suffix = targets()[name]
    native = "Native/Extension" + suffix
    paths = set()
    roots = set()
    for item in entries:
        path = item["path"]
        folded = safe_path(path)
        require(folded not in paths, f"Duplicate staged entry {path}")
        paths.add(folded)
        if path == native:
            require(
                logical["native"] and game["backend"] == "Pak" and item["size"] <= 64 << 20, "Invalid native payload."
            )
        else:
            marker = "/" + logical["pluginName"].lower() + "/content/"
            require(
                path.startswith("Content/" + cook + "/")
                and marker in folded
                and path.endswith((".pak", ".sig", ".utoc", ".ucas")),
                f"Unexpected staged file {path}",
            )
            roots.add(folded.partition(marker)[0])
    paks = {p[:-4] for p in paths if p.endswith(".pak")}
    tocs = {p[:-5] for p in paths if p.endswith(".utoc")}
    data = {p[:-5] for p in paths if p.endswith(".ucas")}
    require(
        len(roots) == 1
        and 0 < len(paks) <= 128
        and tocs <= paks
        and data == tocs
        and bool(tocs) == (game["backend"] == "IoStore")
        and (native.lower() in paths) == logical["native"]
        and all(p[:-4] in paks for p in paths if p.endswith(".sig")),
        "Incomplete staged container set.",
    )


def write_package(
    kind: str,
    releases: dict[str, dict],
    logical: dict,
    build_payload: Callable[[str], AbstractContextManager[Path]],
    output: BinaryIO,
) -> tuple[int, str]:
    """Build each required target and write a complete UMFMOD v5 archive."""
    matrix = package_targets(kind)
    require(set(releases) == matrix.keys(), "Supply a release for every required target.")
    groups = []
    count = 0
    shared = encode(logical)
    output.write(bytes(HEADER.size))
    output.write(shared)
    for name in matrix:
        try:
            entries = []
            with build_payload(name) as payload:
                for path in sorted(files(payload), key=lambda file: file.relative_to(payload).as_posix()):
                    relative = path.relative_to(payload).as_posix()
                    size = path.stat().st_size
                    require(size > 0 and output.tell() + size <= MAX_BYTES, f"Invalid payload size: {relative}")
                    count += 1
                    require(count <= MAX_FILES, "Too many package entries.")
                    with path.open("rb") as source:
                        sha = transfer(source, output, size)
                        require(not source.read(1), f"Payload changed during packaging: {relative}")
                    entries.append({"path": relative, "size": size, "sha256": sha})
            game = releases[name]
            validate_entries(entries, name, game, logical)
            groups.append(dict(profile(game, logical), entries=entries))
        except Exception as exc:
            raise ValueError(f"{name}: {exc}") from exc

    index = encode({"targets": groups})
    offset = output.tell()
    size = offset + len(index)
    require(size <= MAX_BYTES and len(index) <= MAX_INDEX, "The package exceeds the Runtime limits.")
    output.write(index)
    output.seek(0)
    output.write(
        HEADER.pack(
            b"UMFMOD\0\0",
            5,
            0,
            HEADER.size,
            HEADER.size,
            len(shared),
            offset,
            len(index),
            size,
            PACKAGE_KINDS[kind],
        )
    )
    output.flush()
    os.fsync(output.fileno())
    output.seek(0)
    return size, hashlib.file_digest(output, "sha256").hexdigest()
