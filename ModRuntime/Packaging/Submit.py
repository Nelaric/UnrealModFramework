# Copyright (c) 2026 Nelaric Contributors
"""Common file and manifest operations for local Mod packaging."""

import hashlib
import json
import os
import re
import stat
import struct
import unicodedata
from pathlib import Path, PureWindowsPath
from typing import BinaryIO

MAX_BYTES = 64 << 30
MAX_INDEX = 64 << 20
MAX_FILES = 65536
CHUNK = 1 << 20
HEADER = struct.Struct("<8sHHI6Q")
PACKAGE_KINDS = {"all": 0, "macos": 1, "windows-linux": 2}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def encode(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False).encode("ascii")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def filesystem_path(path):
    """Use the extended Windows namespace for local I/O on nested release trees."""
    if os.name != "nt":
        return path
    absolute = os.path.abspath(path)
    if absolute.startswith("\\\\?\\"):
        return Path(absolute)
    if absolute.startswith("\\\\"):
        return Path("\\\\?\\UNC\\" + absolute[2:])
    return Path("\\\\?\\" + absolute)


def hash_file(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def read_json(path):
    return json.loads(path.read_bytes())


def sdk_contract_path(directory):
    current = directory / "SDKContract.json"
    legacy = directory / "SdkContract.json"
    return legacy if not filesystem_path(current).exists() and filesystem_path(legacy).is_file() else current


def transfer(source: BinaryIO, output: BinaryIO, size: int) -> str:
    """Copy a bounded file and return the digest of the bytes written."""
    require(type(size) is int and 0 <= size <= MAX_BYTES, "Invalid payload size.")
    sha = hashlib.sha256()
    while size:
        data = source.read(min(CHUNK, size))
        require(data, "Truncated payload.")
        sha.update(data)
        output.write(data)
        size -= len(data)
    return sha.hexdigest()


def safe_path(path):
    require(isinstance(path, str) and 0 < len(path.encode("utf-8")) <= 512, "Invalid path length.")
    require(".." not in path and not re.search(r'[\x00-\x1f\x7f\\:<>"*?|]', path), f"Unsafe path {path!r}")
    parts = path.split("/")
    require(
        len(parts) <= 32
        and all(
            part and part == part.strip() and not part.endswith(".") and not PureWindowsPath(part).is_reserved()
            for part in parts
        ),
        f"Invalid path {path!r}",
    )
    return unicodedata.normalize("NFC", path).casefold()


def files(root):
    info = root.lstat()
    require(
        not stat.S_ISLNK(info.st_mode) and not getattr(info, "st_file_attributes", 0) & 1024,
        f"Linked source path {root}",
    )
    if stat.S_ISDIR(info.st_mode):
        for child in sorted(root.iterdir()):
            yield from files(child)
    else:
        require(stat.S_ISREG(info.st_mode), f"Expected a regular file at {root}")
        yield root


def source_inventory(entries):
    require(isinstance(entries, list) and 0 < len(entries) <= MAX_FILES, "Invalid source file count.")
    seen = set()
    total = 0
    native = False
    has_units = False
    has_assets = False
    for item in entries:
        path = item["path"]
        name = safe_path(path)
        require(name not in seen, f"Duplicate source {path}")
        seen.add(name)
        size = item["size"]
        require(
            set(item) == {"path", "size", "sha256"}
            and type(size) is int
            and size >= 0
            and re.fullmatch("[a-f0-9]{64}", item["sha256"]),
            f"Invalid source record {path}",
        )
        total += size
        ext = Path(path).suffix.lower()
        if path.startswith("Content/"):
            require(ext in {".umap", ".uasset", ".ubulk", ".uexp", ".uptnl"}, f"Unsupported asset {path}")
            has_assets |= ext in {".uasset", ".umap"}
        else:
            require(
                path.startswith("Native/") and ext in {".cpp", ".c", ".h", ".hpp", ".inl"},
                f"Expected native C/C++ source, got {path}",
            )
            has_units |= ext in {".c", ".cpp"}
            native = True
    require(total <= MAX_BYTES and has_assets and native == has_units, "Oversized or incomplete source tree.")
    return native


def declaration(mod, items, native):
    name = mod["pluginName"]
    result = {
        "format": "UMF.ModPackage",
        "schemaVersion": 5,
        "version": mod["version"],
        "modId": name.lower(),
        "pluginName": name,
        "packageRoot": "/" + name + "/",
        "native": native,
        "lifecycleClasses": mod["lifecycleClasses"],
        "sourceSha256": digest(encode(items)),
    }
    if "extensions" in mod:
        result["extensions"] = mod["extensions"]
    return result
