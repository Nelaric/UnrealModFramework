# Copyright (c) 2026 Nelaric Contributors
"""Submit one immutable snapshot using the publisher's pinned build endpoint."""

import contextlib
import hashlib
import json
import os
import re
import stat
import struct
import subprocess
import sys
import tempfile
import unicodedata
from pathlib import Path, PureWindowsPath

MAX_BYTES = 64 << 30
MAX_FRAME = 64 << 20
MAX_FILES = 65536
CHUNK = 1 << 20
HEADER = struct.Struct("<8sHHI6Q")
SIGNATURE_SIZE = 64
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


def frame(stream, obj):
    data = encode(obj)
    require(len(data) <= MAX_FRAME, "Protocol metadata is too large.")
    stream.write(struct.pack("<I", len(data)))
    stream.write(data)


def receive(stream):
    prefix = stream.read(4)
    require(len(prefix) == 4, "The build node returned no response.")
    size = struct.unpack("<I", prefix)[0]
    require(0 < size <= MAX_FRAME, "Invalid protocol frame size.")
    data = stream.read(size)
    require(len(data) == size, "Truncated build response.")
    value = json.loads(data)
    require(isinstance(value, dict) and data == encode(value), "Invalid build protocol metadata.")
    return value


def transfer(source, output, size):
    require(type(size) is int and 0 <= size <= MAX_BYTES, "Invalid payload size.")
    sha = hashlib.sha256()
    while size:
        data = source.read(min(CHUNK, size))
        require(data, "Truncated payload.")
        sha.update(data)
        if output is not None:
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


def connect(endpoint, keys):
    host, user, port = endpoint["host"], endpoint["user"], endpoint["port"]
    key = endpoint["hostKey"]
    require(
        re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9.-]*", host)
        and re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.-]*", user)
        and type(port) is int
        and 0 < port <= 65535
        and re.fullmatch(r"ssh-ed25519 [A-Za-z0-9+/=]+", key),
        "Invalid build endpoint.",
    )
    keys.write_text("umf-build " + key + "\n", encoding="ascii")
    ssh = Path(os.environ["SystemRoot"], "System32/OpenSSH/ssh.exe") if os.name == "nt" else Path("/usr/bin/ssh")
    return [
        str(ssh),
        "-T",
        "-F",
        "none",
        "-p",
        str(port),
        "-l",
        user,
        "-o",
        "BatchMode=yes",
        "-o",
        "StrictHostKeyChecking=yes",
        "-o",
        "HostKeyAlias=umf-build",
        "-o",
        "GlobalKnownHostsFile=none",
        "-o",
        f'UserKnownHostsFile="{keys.as_posix()}"',
        "-o",
        "HostKeyAlgorithms=ssh-ed25519",
        "-o",
        "ForwardAgent=no",
        "-o",
        "ConnectTimeout=30",
        "-o",
        "ServerAliveInterval=30",
        host,
        "umf-build",
    ]


@contextlib.contextmanager
def remote(endpoint, request, work):
    """Binary stdin/stdout only. Never send a remote command or path supplied by an author."""
    argv = connect(endpoint, work / "known_hosts")
    with request.open("rb") as incoming, tempfile.TemporaryFile() as log:
        with subprocess.Popen(argv, stdin=incoming, stdout=subprocess.PIPE, stderr=log) as process:
            try:
                yield process.stdout
                require(not process.stdout.read(1), "Trailing data from the build service.")
                require(process.wait() == 0, "The build service failed.")
            except Exception as exc:
                process.kill()
                process.wait()
                log.seek(max(0, log.seek(0, os.SEEK_END) - 32768))
                raise ValueError(f"{exc}\n{log.read().decode('utf-8', 'replace')}") from exc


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


def verify_download(stream, request, native, package_kind="all"):
    """Bind the downloaded metadata to the submission and the SDK's complete pinned release set."""
    length = stream.seek(0, os.SEEK_END)
    stream.seek(0)
    magic, major, minor, size, start, logical_size, offset, index_size, total, flags = HEADER.unpack(
        stream.read(HEADER.size)
    )
    require(
        package_kind in PACKAGE_KINDS
        and (magic, major, minor, size, start, total, flags)
        == (b"UMFMOD\0\0", 5, 0, HEADER.size, HEADER.size, length, PACKAGE_KINDS[package_kind])
        and 0 < logical_size <= CHUNK
        and 0 < index_size <= MAX_FRAME
        and start + logical_size < offset
        and offset + index_size + SIGNATURE_SIZE == length,
        "Invalid signed package layout.",
    )
    logical = stream.read(logical_size)
    expected = declaration(request["mod"], request["files"], native)
    require(logical == encode(expected), "The package does not describe the submitted Mod.")
    stream.seek(offset)
    releases = {}
    end = start + logical_size
    for group in json.loads(stream.read(index_size))["targets"]:
        profile = json.loads(group["profile"])
        game = profile["release"]
        name = game["targetPlatform"] + "-" + game["targetArchitecture"]
        require(
            name not in releases
            and group["entries"]
            and profile["manifestSha256"] == digest(logical)
            and group["cookProfileId"] == digest(group["profile"].encode("ascii")),
            f"Invalid cook profile for {name}.",
        )
        releases[name] = game
        end += sum(item["size"] for item in group["entries"])
    require(
        end == offset and digest(encode(releases)) == request["serviceId"],
        "The package is incomplete or belongs to another Game release.",
    )


def submit(job, resources, work, out):
    service = read_json(resources / "BuildService.json")
    contract = sdk_contract_path(resources)
    if not contract.is_file():
        contract = sdk_contract_path(resources.parent / "Contract")
    require(
        service["sdkContractSha256"] == hash_file(contract),
        "The authoring SDK differs from the published contract.",
    )
    sources = {}
    for folder in ("Content", "Native"):
        root = Path(job[folder.lower()])
        if folder == "Native" and not root.exists() and not root.is_symlink():
            continue
        for source in files(root):
            path = folder + "/" + source.relative_to(root).as_posix()
            sources[path] = source
    items = [
        {"path": name, "size": path.stat().st_size, "sha256": hash_file(path)} for name, path in sorted(sources.items())
    ]
    native = source_inventory(items)
    request = {"serviceId": service["id"], "mod": job["mod"], "files": items}
    request_file = work / "source"
    with request_file.open("xb") as snapshot:
        frame(snapshot, request)
        for item in items:
            with sources[item["path"]].open("rb") as source:
                require(
                    transfer(source, snapshot, item["size"]) == item["sha256"] and not source.read(1),
                    f"Source changed during submission: {item['path']}",
                )
    print(f"Submitting {job['mod']['pluginName']} to {service['endpoint']['host']}", flush=True)
    with remote(service["endpoint"], request_file, work) as response:
        result = receive(response)
        require(result["requestId"] == digest(encode(request)), "Received a different build.")
        require(transfer(response, out, result["size"]) == result["sha256"], "Package transfer failed integrity.")
        out.flush()
        os.fsync(out.fileno())
    print("Verifying Mod package", flush=True)
    verify_download(out, request, native, service.get("packageKind", "all"))
    out.seek(0)
    require(transfer(out, None, result["size"]) == result["sha256"], "Written package failed integrity.")
    return result


def main(request):
    result_file = request.parent / "Response.json"
    try:
        job = read_json(request)
        output = Path(job["output"])
        output.parent.mkdir(parents=True, exist_ok=True)
        partial = output.with_name(output.name + "." + request.parent.name + ".partial")
        require(not partial.exists() and not output.exists(), "Use a fresh output path.")
        with tempfile.TemporaryDirectory(dir=request.parent) as scratch:
            file = partial.open("x+b")
            try:
                with file:
                    result = submit(job, Path(__file__).resolve().parent, Path(scratch), file)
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
    sys.exit(main(Path(sys.argv[1])))
