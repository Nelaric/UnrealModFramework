# Copyright (c) 2026 Nelaric Contributors
"""Publisher-only release assembly, scheduling and UMFMOD v5 writer."""

import contextlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from Submit import (
    HEADER,
    MAX_BYTES,
    MAX_FILES,
    MAX_FRAME,
    PACKAGE_KINDS,
    SIGNATURE_SIZE,
    connect,
    declaration,
    digest,
    encode,
    filesystem_path,
    frame,
    hash_file,
    read_json,
    receive,
    remote,
    require,
    safe_path,
    sdk_contract_path,
    source_inventory,
    transfer,
)

MATRIX = Path(__file__).resolve().parents[1] / "Source/Runtime/ModLoader/Private/ModPackageTargets.inl"
SHARED = (
    "baseReleaseVersion",
    "contractHash",
    "projectionHash",
    "nativeABIHash",
    "sdkContractSha256",
    "engineVersion",
    "buildPublicKey",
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


def public_key(key):
    der = subprocess.check_output(
        ["openssl", "pkey", "-in", key, "-pubout", "-outform", "DER"], stdin=subprocess.DEVNULL
    )
    require(len(der) == 44 and der[:12].hex() == "302a300506032b6570032100", "Expected an Ed25519 key.")
    return der[12:].hex()


def check_release(name, game, common):
    platform, arch, cook, _ = targets()[name]
    require(
        game["format"] == "UMF.GameRelease"
        and game["schemaVersion"] == 2
        and (game["targetPlatform"], game["targetArchitecture"], game["cookPlatform"]) == (platform, arch, cook)
        and game["backend"] in ("Pak", "IoStore")
        and game["cookConfiguration"] in ("Shipping", "Development"),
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
    for field in (
        "cookInputsHash",
        "baseRegistrySha256",
        "sdkFingerprint",
        "contractHash",
        "projectionHash",
        "nativeABIHash",
        "sdkContractSha256",
        "buildPublicKey",
    ):
        require(re.fullmatch("[a-f0-9]{64}", game[field]), f"{name}: invalid {field}.")


def publish(config, destination):
    """Discover the verified releases from their nodes and publish one immutable service and authoring SDK."""
    package_kind = config.get("packageKind", "all")
    matrix = package_targets(package_kind)
    require(set(config["nodes"]) == matrix.keys(), "Supply a node for every required target.")
    bundle = Path(config["bundle"]).resolve(strict=True)
    destination = destination.resolve()
    require(not destination.exists() and not destination.is_relative_to(bundle), "Use a fresh release directory.")
    key = Path(config["key"]).resolve(strict=True)
    subprocess.run([config["mdt"], "inspect", "--bundle", bundle], check=True, stdout=subprocess.DEVNULL)
    sdk = read_json(bundle / "Manifest.json")
    common = {field: sdk[field] for field in ("contractHash", "projectionHash", "nativeABIHash", "sdkVersion")}
    contract = sdk_contract_path(bundle / "Contract").resolve(strict=True)
    common.update(buildPublicKey=public_key(key), sdkContractSha256=hash_file(contract))
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as tmp:
        work = Path(tmp)
        connect(config["endpoint"], work / "known_hosts")
        request = work / "describe"
        releases = {}
        for name in matrix:
            with request.open("wb") as out:
                frame(out, {"describe": name})
            try:
                with remote(config["nodes"][name], request, work) as stream:
                    game = receive(stream)
            except Exception as exc:
                raise ValueError(f"Cannot publish {name}: {exc}") from exc
            check_release(name, game, common)
            if game.get("macTeamId"):
                require(
                    config.get("macSigning", {}).get("team") == game["macTeamId"],
                    f"{name} requires the game's Team ID for library validation.",
                )
            common = game
            releases[name] = game
        incoming = work / "incoming"
        author_sdk = incoming / "Author"
        resources = author_sdk / "Plugins/ModDevelopmentSDKEditor/Resources"
        shutil.copytree(filesystem_path(bundle / "Plugins"), filesystem_path(author_sdk / "Plugins"))
        shutil.copytree(filesystem_path(bundle / "Native"), filesystem_path(author_sdk / "Native"))
        shutil.copyfile(contract, resources / contract.name)
        service_id = digest(encode(releases))
        service = {"id": service_id, "endpoint": config["endpoint"], "sdkContractSha256": common["sdkContractSha256"]}
        if package_kind != "all":
            service["packageKind"] = package_kind
        (resources / "BuildService.json").write_bytes(encode(service))
        require((resources / "Submit.py").is_file(), "Rebuild the SDK with the current development plugin.")
        catalog = {"id": service_id, "nodes": config["nodes"], "key": str(key), "releases": releases}
        if package_kind != "all":
            catalog["packageKind"] = package_kind
        if "macSigning" in config:
            signing = config["macSigning"]
            require(
                sys.platform == "darwin"
                and re.fullmatch("[A-Z0-9]{10}", signing["team"])
                and re.fullmatch("[a-fA-F0-9]{40}", signing["identity"]),
                "Invalid Mac signing host or identity.",
            )
            catalog["macSigning"] = dict(
                signing,
                approvals=str(Path(signing["approvals"]).resolve(strict=True)),
                mbt=str(Path(config["mbt"]).resolve(strict=True)),
            )
        (incoming / "Catalog.json").write_bytes(encode(catalog))
        incoming.rename(destination)
    print(f"Authoring SDK: {destination / 'Author'}")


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
    require(
        not native or result.get("extensions", {}).get("schemaVersion") == 2,
        "Native source needs a schema 2 extension declaration.",
    )
    require(len(encode(result)) <= 1 << 20, "The Mod declaration is too large.")
    return result


def profile(game, logical):
    data = encode({"release": game, "manifestSha256": digest(encode(logical))})
    return {"profile": data.decode("ascii"), "cookProfileId": digest(data)}


def validate_group(group, name, game, logical):
    require(
        set(group) == {"profile", "cookProfileId", "entries"}
        and all(group[k] == v for k, v in profile(game, logical).items()),
        "Worker returned a different Mod or release.",
    )
    entries = group["entries"]
    require(isinstance(entries, list) and 0 < len(entries) <= MAX_FILES, "Invalid staged entry count.")
    _, _, cook, suffix = targets()[name]
    native = "Native/Extension" + suffix
    paths = set()
    previous = ""
    roots = set()
    for item in entries:
        path = item["path"]
        folded = safe_path(path)
        require(
            set(item) == {"path", "size", "sha256"}
            and folded not in paths
            and previous < path
            and type(item["size"]) is int
            and 0 < item["size"] <= MAX_BYTES
            and re.fullmatch("[a-f0-9]{64}", item["sha256"]),
            f"Invalid staged entry {path}",
        )
        paths.add(folded)
        previous = path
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


def sign_library(policy, logical, name, item, response, work, output):
    """Signing identities stay outside workers. Sign only explicitly approved image bytes."""
    approval = read_json(Path(policy["approvals"]))
    sha = item["sha256"]
    require(
        approval.get(logical["sourceSha256"], {}).get(name) == sha,
        f"Game publisher approval required for source {logical['sourceSha256']}, {name} image {sha}.",
    )
    library = work / (name + ".dylib")
    with library.open("xb") as file:
        require(transfer(response, file, item["size"]) == sha, "Invalid Mac signing input.")
    subprocess.run(
        ["codesign", "--force", "--timestamp", "--sign", policy["identity"], library], stdout=sys.stderr, check=True
    )
    requirement = f'anchor apple generic and certificate leaf[subject.OU] = "{policy["team"]}"'
    subprocess.run(
        ["codesign", "--verify", "--strict", "-R", "=" + requirement, library], stdout=sys.stderr, check=True
    )
    subprocess.run(
        [
            policy["mbt"],
            "inspect-extension",
            "--file",
            library,
            "--platform",
            "Mac",
            "--architecture",
            targets()[name][1],
        ],
        stdout=sys.stderr,
        check=True,
    )
    item["size"] = library.stat().st_size
    require(item["size"] <= 64 << 20 and output.tell() + item["size"] <= MAX_BYTES, "Oversized signed dylib.")
    with library.open("rb") as file:
        item["sha256"] = transfer(file, output, item["size"])


def assemble(catalog, logical, items, work, output):
    """Dispatch the immutable source snapshot to each required worker."""
    node_request = work / "node"

    @contextlib.contextmanager
    def open_payload(name):
        with node_request.open("wb") as out, (work / "source").open("rb") as source:
            frame(out, {"target": name, "release": catalog["releases"][name], "manifest": logical, "files": items})
            shutil.copyfileobj(source, out, 1 << 20)
        with remote(catalog["nodes"][name], node_request, work) as response:
            yield response

    return write_package(catalog, logical, open_payload, work, output)


def write_package(catalog, logical, open_payload, work, output):
    """Verify worker streams and sign the complete index for the publisher's package kind."""
    package_kind = catalog.get("packageKind", "all")
    matrix = package_targets(package_kind)
    releases = catalog["releases"]
    require(set(releases) == matrix.keys(), "Supply a release for every required target.")
    release_key = public_key(catalog["key"])
    common = {"buildPublicKey": release_key}
    groups = []
    count = 0
    shared = encode(logical)
    output.write(bytes(HEADER.size))
    output.write(shared)
    for name in matrix:
        try:
            game = releases[name]
            check_release(name, game, common)
            common = game
            if logical["native"] and game["macTeamId"]:
                require(
                    catalog.get("macSigning", {}).get("team") == game["macTeamId"],
                    "Missing or incompatible signing team.",
                )
            with open_payload(name) as response:
                group = receive(response)
                validate_group(group, name, game, logical)
                count += len(group["entries"])
                require(count <= MAX_FILES, "Too many package entries.")
                for item in group["entries"]:
                    require(output.tell() + item["size"] <= MAX_BYTES, "Package exceeds 64 GiB.")
                    if item["path"] == "Native/Extension.dylib" and "macSigning" in catalog:
                        sign_library(catalog["macSigning"], logical, name, item, response, work, output)
                        continue
                    require(
                        transfer(response, output, item["size"]) == item["sha256"],
                        f"Corrupt transfer of {item['path']}",
                    )
                require(not response.read(1), "Unexpected extra worker data.")
                groups.append(group)
        except Exception as exc:
            raise ValueError(f"{name}: {exc}") from exc
    index = encode({"targets": groups})
    offset = output.tell()
    size = offset + len(index) + SIGNATURE_SIZE
    require(size <= MAX_BYTES and len(index) <= MAX_FRAME, "The package exceeds the Runtime limits.")
    header = HEADER.pack(
        b"UMFMOD\0\0",
        5,
        0,
        HEADER.size,
        HEADER.size,
        len(shared),
        offset,
        len(index),
        size,
        PACKAGE_KINDS[package_kind],
    )
    output.write(index)
    output.seek(0)
    output.write(header)
    output.seek(0)
    require(output.read(len(header)) == header and output.read(len(shared)) == shared, "Metadata write failed.")
    for group in groups:
        for item in group["entries"]:
            require(transfer(output, None, item["size"]) == item["sha256"], "Payload read-back failed.")
    require(output.read(len(index)) == index, "Index read-back failed.")
    message = work / "sign"
    message.write_bytes(b"UMFMOD5:" + digest(header + shared + index).encode("ascii"))
    signature = subprocess.check_output(
        ["openssl", "pkeyutl", "-rawin", "-sign", "-inkey", catalog["key"], "-in", message]
    )
    require(len(signature) == SIGNATURE_SIZE, "Invalid signature length.")
    # Verify against the frozen release key, even if the provider rotated its private key mid-job.
    signed = work / "signature"
    signed.write_bytes(signature)
    key = work / "release.der"
    key.write_bytes(bytes.fromhex("302a300506032b6570032100" + release_key))
    subprocess.run(
        [
            "openssl",
            "pkeyutl",
            "-verify",
            "-rawin",
            "-pubin",
            "-keyform",
            "DER",
            "-inkey",
            key,
            "-in",
            message,
            "-sigfile",
            signed,
        ],
        stdout=subprocess.DEVNULL,
        check=True,
    )
    output.write(signature)
    output.flush()
    os.fsync(output.fileno())
    output.seek(0)
    return size, transfer(output, None, size)


def serve(root):
    catalog = read_json(root / "Catalog.json")
    incoming = sys.stdin.buffer
    request = receive(incoming)
    require(
        set(request) == {"serviceId", "mod", "files"}
        and set(request["mod"]) <= {"engineVersion", "lifecycleClasses", "pluginName", "version", "extensions"},
        "Unsupported packaging inputs.",
    )
    releases = catalog["releases"]
    require(
        request["serviceId"] == catalog["id"] == digest(encode(releases))
        and set(releases) == package_targets(catalog.get("packageKind", "all")).keys(),
        "The service does not match this SDK release.",
    )
    contract = sdk_contract_path(root / "Author/Plugins/ModDevelopmentSDKEditor/Resources")
    common = {
        "buildPublicKey": public_key(catalog["key"]),
        "sdkContractSha256": hash_file(contract),
        "engineVersion": request["mod"]["engineVersion"],
    }
    items = request["files"]
    logical = manifest(request["mod"], items, read_json(contract))
    for name, release in releases.items():
        check_release(name, release, common)
        require(not logical["native"] or release["backend"] == "Pak", f"{name}: native extensions require Pak.")
        if logical["native"] and release["macTeamId"]:
            require(
                catalog.get("macSigning", {}).get("team") == release["macTeamId"],
                f"{name}: missing or incompatible signing team.",
            )
        common = release
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        with (work / "source").open("xb") as out:
            for item in items:
                require(transfer(incoming, out, item["size"]) == item["sha256"], f"Source changed: {item['path']}")
        require(not incoming.read(1), "Unexpected extra source data.")
        with (work / "aggregate").open("x+b") as out:
            size, sha = assemble(catalog, logical, items, work, out)
            frame(sys.stdout.buffer, {"size": size, "sha256": sha, "requestId": digest(encode(request))})
            out.seek(0)
            shutil.copyfileobj(out, sys.stdout.buffer, 1 << 20)


if __name__ == "__main__":
    try:
        match sys.argv[1:]:
            case ["public-key", key]:
                print(public_key(key))
            case ["publish", config, destination]:
                publish(read_json(Path(config)), Path(destination))
            case ["serve", root]:
                serve(Path(root))
            case _:
                raise ValueError("Use public-key <key>, publish <config> <directory> or serve <directory>.")
    except Exception as exc:
        sys.exit(str(exc))
