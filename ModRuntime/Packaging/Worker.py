# Copyright (c) 2026 Nelaric Contributors
"""Prepare immutable game releases on licensed hosts and build one inspected DLC per worker request."""

import re
import shutil
import sys
import tempfile
from contextlib import ExitStack
from pathlib import Path

from Service import check_release, manifest, profile, targets, validate_group
from Submit import (
    digest,
    encode,
    files,
    filesystem_path,
    frame,
    hash_file,
    read_json,
    receive,
    require,
    sdk_contract_path,
    transfer,
)
from Toolchain import (
    CPU,
    HEADLESS,
    HOST,
    compile_extension,
    cook,
    editor,
    editor_environment,
    mac_minimum,
    project_build_environment,
    recipe,
    run,
    uat,
)

PROJECT_TREES = ("Binaries", "Build", "Config", "Content", "Platforms", "Plugins", "Source")
SKIP = shutil.ignore_patterns(".git", "Saved", "Intermediate", "DerivedDataCache", "__pycache__")


def mirror(source, root, binaries):
    root.mkdir()
    project = root / source.name
    shutil.copyfile(source, project)
    exports = source.with_suffix(".modexport")
    if exports.exists():
        shutil.copyfile(exports, root / exports.name)
    for folder in PROJECT_TREES:
        if folder == "Binaries" and not binaries:
            continue
        path = source.parent / folder
        if path.is_dir():
            shutil.copytree(filesystem_path(path), filesystem_path(root / folder), ignore=SKIP)
    return project


def tree_hash(path):
    inventory = {file.relative_to(path).as_posix(): hash_file(file) for file in files(path)}
    return digest(encode(inventory))


def cook_inputs(engine, project, registry_dir, native, compiler):
    return digest(
        encode(
            {
                "engine": hash_file(engine / "Build/Build.version"),
                "editor": hash_file(editor(engine)),
                "uat": hash_file(uat(engine)[1]),
                "project": tree_hash(project.parent),
                "registry": tree_hash(registry_dir),
                "headers": tree_hash(native),
                "compiler": hash_file(compiler),
            }
        )
    )


def prepare_node(config, root, name):
    spec = targets()[name]
    platform, arch, cook_name, _ = spec
    release = config["release"]
    project = Path(config["project"]).resolve(strict=True)
    engine = Path(config["engine"]).resolve(strict=True)
    bundle = Path(config["bundle"]).resolve(strict=True)
    require(
        not root.is_relative_to(project.parent) and not root.is_relative_to(bundle),
        "Prepare outside the Game project and SDK.",
    )
    mbt = Path(config["mbt"]).resolve(strict=True)
    mdt = Path(config["mdt"]).resolve(strict=True)
    run([mdt, "inspect", "--bundle", bundle], root)
    run(
        [*uat(engine), "Turnkey", "-command=VerifySdk", "-UpdateIfNeeded", "-unattended", f"-platform={platform}"], root
    )
    compiler = recipe(engine, spec)[0]
    build = mirror(project, root / "Game", False)
    sdk_plugin = read_json(bundle / "Manifest.json")["pluginName"]
    sdk_source = bundle / "Host/Plugins" / sdk_plugin
    installed = build.parent / "Plugins" / sdk_plugin
    require(not installed.exists(), "Use a clean publisher checkout without the generated SDK.")
    shutil.copytree(filesystem_path(sdk_source), filesystem_path(installed))
    desc = read_json(build)
    plugins = desc.setdefault("Plugins", [])
    plugins[:] = [item for item in plugins if item["Name"] != sdk_plugin]
    plugins.append({"Name": sdk_plugin, "Enabled": True})
    build.write_bytes(encode(desc))
    mode = config["configuration"]
    for target, system, machine, configuration in (
        (config["editorTarget"], HOST, CPU, "Development"),
        (config["gameTarget"], platform, arch, mode),
    ):
        environment = project_build_environment(system, machine)
        ubt_args = [f"-Architecture={machine}", "-NoEngineChanges", "-NoHotReloadFromIDE"]
        if system in ("Linux", "LinuxArm64"):
            ubt_args.append("-NoDumpSyms")
        if environment is not None:
            for key, option in (
                ("UMF_MSVC_VERSION", "CompilerVersion"),
                ("UMF_WINDOWS_SDK_VERSION", "WindowsSDKVersion"),
            ):
                if value := environment.get(key):
                    ubt_args.append(f"-{option}={value}")
        run(
            [
                *uat(engine),
                "BuildTarget",
                f"-project={build}",
                f"-target={target}",
                f"-platform={system}",
                f"-configuration={configuration}",
                "-ubtargs=" + " ".join(ubt_args),
                "-unattended",
            ],
            build.parent,
            environment,
        )
    link = (
        build.parent
        / "Intermediate/ModTools/ModHeaderTool/HostTargets"
        / config["gameTarget"]
        / platform
        / mode
        / arch
        / "host-link.json"
    )
    game = {
        "targetPlatform": platform,
        "targetArchitecture": arch,
        "backend": config["backend"],
        "cookConfiguration": mode,
    }
    stage = root / "Stage"
    cook(engine, build, stage, game, [f"-createreleaseversion={release}", "-target=" + config["gameTarget"]])
    candidates = [
        p.parent.parent
        for p in stage.rglob("Paks")
        if p.is_dir() and p.parent.name == "Content" and p.parent.parent.name == project.stem
    ]
    require(len(candidates) == 1, f"Expected one staged {project.stem}/Content/Paks in {stage}")
    registry = build.parent / "Releases" / release / cook_name
    template = mirror(build, root / "Template", True)
    support = {
        "buildPublicKey": config["buildPublicKey"],
        "cookInputsHash": cook_inputs(engine, template, registry, bundle / "Native", compiler),
    }
    if platform == "Mac" and "macTeamId" in config:
        require(re.fullmatch("[A-Z0-9]{10}", config["macTeamId"]), "Invalid Apple developer Team ID.")
        support["macTeamId"] = config["macTeamId"]
    support_file = root / "Support.json"
    support_file.write_bytes(encode(support))
    sdk = root / "SDK"
    run(
        [
            mdt,
            "publish-game-release",
            "--bundle",
            bundle,
            "--link",
            link,
            "--registry",
            registry / "AssetRegistry.bin",
            "--stage-project",
            candidates[0],
            "--support",
            support_file,
            "--sdk",
            sdk,
        ],
        root,
    )
    published = read_json(sdk / "GameRelease.json")
    check_release(name, published, {})
    require(all(game[k] == published[k] for k in game), "The Game stage differs from the requested configuration.")
    runtime = {
        "project": template.name,
        "engine": str(engine),
        "mbt": str(mbt),
        "gameTarget": config["gameTarget"],
        "compilerHash": hash_file(compiler),
    }
    if platform == "Mac":
        runtime["macMinimum"] = mac_minimum(link)
    (root / "Node.json").write_bytes(encode(runtime))


def prepare(config, root):
    require(
        re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,127}", config["release"])
        and ".." not in config["release"]
        and config["backend"] in ("Pak", "IoStore")
        and config["configuration"] in ("Shipping", "Development")
        and re.fullmatch("[a-f0-9]{64}", config["buildPublicKey"]),
        "Invalid Game release settings.",
    )
    names = config["targets"]
    require(names and len(set(names)) == len(names) and set(names) <= targets().keys(), "Unknown worker assignment.")
    root.mkdir(parents=True, exist_ok=True)
    destinations = {name: root / name for name in names}
    for name, destination in destinations.items():
        require(
            not destination.exists() and not destination.is_symlink(),
            f"{name}: release directory already exists at {destination}.",
        )

    with ExitStack() as cleanup:
        prepared = {}
        for name in names:
            try:
                work = Path(cleanup.enter_context(tempfile.TemporaryDirectory(prefix=".p-", dir=root)))
                prepare_node(config, work, name)
                prepared[name] = work
            except Exception as exc:
                raise RuntimeError(f"{name}: {exc}") from exc

        for name, work in prepared.items():
            destination = destinations[name]
            work.rename(destination)
            print(
                f"{name}: staged Game at {destination / 'Stage'}, verified worker inputs at {destination / 'SDK'}",
                flush=True,
            )


def release_sdk_directory(root):
    sdk = root / "SDK"
    legacy = root / "Kit"
    return legacy if not filesystem_path(sdk).exists() and filesystem_path(legacy).is_dir() else sdk


def check_inputs(root, config, game, name):
    engine = Path(config["engine"])
    template = root / "Template" / config["project"]
    sdk = release_sdk_directory(root)
    registry = sdk / "Releases" / game["baseReleaseVersion"] / game["cookPlatform"]
    compiler = recipe(engine, targets()[name])[0]
    require(
        hash_file(sdk_contract_path(sdk)) == game["sdkContractSha256"]
        and hash_file(registry / "AssetRegistry.bin") == game["baseRegistrySha256"]
        and cook_inputs(engine, template, registry, sdk / "Native", compiler) == game["cookInputsHash"],
        f"{name}: stale engine, native toolchain, Game cook template or release inputs.",
    )


def create_plugin(project, logical, items, stream, work):
    name = logical["pluginName"]
    plugin = project.parent / "Plugins" / name
    descriptor = read_json(project)
    plugins = descriptor.setdefault("Plugins", [])
    require(
        all(p["Name"].lower() != name.lower() for p in plugins)
        and all(p.stem.lower() != name.lower() for p in (project.parent / "Plugins").rglob("*.uplugin")),
        "Mod name conflicts with a Game plugin.",
    )
    plugin.mkdir()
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
    for item in items:
        # Keep native sources out of UE's plugin discovery and rules compilation paths.
        target = (work if item["path"].startswith("Native/") else plugin) / item["path"]
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open("xb") as out:
            require(transfer(stream, out, item["size"]) == item["sha256"], f"Bad source {item['path']}")
    require(not stream.read(1), "Unexpected trailing source bytes.")
    return file


def build(root, name, config, work, request, stream):
    spec = targets()[name]
    game, logical, items = request["release"], request["manifest"], request["files"]
    sdk = release_sdk_directory(root)
    require(
        manifest(logical, items, read_json(sdk_contract_path(sdk))) == logical,
        "Inconsistent Mod declaration or SDK contract.",
    )
    engine = Path(config["engine"])
    template = root / "Template"
    project = work / "Game" / config["project"]
    shutil.copytree(filesystem_path(template), filesystem_path(project.parent))
    require(
        all(p.stem.casefold() != logical["modId"] for p in (engine / "Plugins").rglob("*.uplugin")),
        "Mod name conflicts with an engine plugin.",
    )
    plugin = create_plugin(project, logical, items, stream, work)
    payload = work / "Payload"
    payload.mkdir()
    if logical["native"]:
        require(game["backend"] == "Pak", "Native extensions require a Pak base release.")
        compile_extension(
            config,
            spec,
            work / "Native",
            sdk / "Native/Include/SDK/Public",
            payload / ("Native/Extension" + spec[3]),
            work,
        )
    stage = work / "Stage"
    cook(
        engine,
        project,
        stage,
        game,
        [
            "-target=" + config["gameTarget"],
            f"-dlcname={plugin}",
            "-basedonreleaseversion=" + game["baseReleaseVersion"],
            f"-basedonreleaseversionroot={sdk / 'Releases'}",
            f"-cookoutputdir={work / 'Cooked' / spec[2]}",
        ],
    )
    for file in files(stage):
        relative = file.relative_to(stage).as_posix()
        if "/" + logical["modId"] + "/content/" not in relative.lower():
            continue
        require(relative.startswith(spec[2] + "/"), f"Unexpected UAT stage platform: {relative}")
        # Strip the OS application wrapper, never the UAT cook platform or the native mount point.
        if spec[0] == "Mac" and ".app/Contents/UE/" in relative:
            relative = spec[2] + "/" + relative.split(".app/Contents/UE/", 1)[1]
        dest = payload / "Content" / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        require(not dest.exists(), f"Duplicate staged path {relative}")
        file.rename(dest)
    entries = [
        {"path": p.relative_to(payload).as_posix(), "size": p.stat().st_size, "sha256": hash_file(p)}
        for p in files(payload)
    ]
    group = dict(profile(game, logical), entries=sorted(entries, key=lambda entry: entry["path"]))
    validate_group(group, name, game, logical)
    for filename, data in (("Manifest", logical), ("Group", group), ("Release", game)):
        (work / (filename + ".json")).write_bytes(encode(data))
    run(
        [
            editor(engine),
            project,
            "-run=ModRuntimeEditor.ModInspectCook",
            f"-Directory={work.as_posix()}",
            "-unattended",
            "-NullRHI",
            "-nosplash",
            "-stdout",
            "-FullStdOutLogOutput",
            *HEADLESS,
        ],
        project.parent,
        editor_environment(engine, project),
    )
    check_inputs(root, config, game, name)
    return group


def serve(root):
    source = sys.stdin.buffer
    out = sys.stdout.buffer
    request = receive(source)
    name = request.get("describe", request.get("target"))
    require(name in targets(), "Invalid worker assignment.")
    node = root / name
    config = read_json(node / "Node.json")
    game = read_json(release_sdk_directory(node) / "GameRelease.json")
    check_release(name, game, {})
    check_inputs(node, config, game, name)
    if request == {"describe": name}:
        frame(out, game)
        return
    require(request["release"] == game, "The node no longer hosts the requested Game release.")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        group = build(node, name, config, work, request, source)
        frame(out, group)
        for item in group["entries"]:
            with (work / "Payload" / item["path"]).open("rb") as file:
                require(transfer(file, out, item["size"]) == item["sha256"], "Cook output changed.")


if __name__ == "__main__":
    try:
        match sys.argv[1:]:
            case ["prepare", config, directory]:
                prepare(read_json(Path(config)), Path(directory).resolve())
            case ["serve", directory]:
                serve(Path(directory).resolve(strict=True))
            case _:
                raise ValueError("Use prepare <config> <directory> or serve <directory>.")
    except Exception as exc:
        sys.exit(str(exc))
