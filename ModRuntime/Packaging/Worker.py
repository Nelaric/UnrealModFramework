# Copyright (c) 2026 Nelaric Contributors
"""Prepare offline game release data and publish a host-specific author SDK."""

import re
import shutil
import sys
import tempfile
from contextlib import ExitStack
from pathlib import Path

from Service import check_release, package_targets, targets
from Submit import encode, filesystem_path, read_json, require, sdk_contract_path
from Toolchain import (
    CPU,
    HOST,
    cook,
    local_package_kind,
    mac_minimum,
    project_build_environment,
    run,
    sdk_build_tool,
    uat,
    windows_toolchain_paths,
    xcode_source,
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
            shutil.copytree(filesystem_path(path), filesystem_path(root / folder), ignore=SKIP, symlinks=HOST == "Mac")
    return project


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
    mdt = Path(config["mdt"]).resolve(strict=True)
    turnkey = [*uat(engine), "Turnkey", "-command=VerifySdk", "-unattended", f"-platform={platform}"]
    if platform != "Mac":
        turnkey.append("-UpdateIfNeeded")
    run(turnkey, root)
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
    support = {}
    if "compatibility" in config:
        support["compatibility"] = config["compatibility"]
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
        "project": project.name,
        "gameTarget": config["gameTarget"],
    }
    if platform == "Mac":
        runtime["macMinimum"] = mac_minimum(link)
    (root / "Cook.json").write_bytes(encode(runtime))


def prepare(config, root):
    require(
        re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,127}", config["release"])
        and ".." not in config["release"]
        and config["backend"] in ("Pak", "IoStore")
        and config["configuration"] in ("Shipping", "Development"),
        "Invalid Game release settings.",
    )
    names = config["targets"]
    require(names and len(set(names)) == len(names) and set(names) <= targets().keys(), "Unknown game release target.")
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
                f"{name}: staged Game at {destination / 'Stage'}, release SDK at {destination / 'SDK'}",
                flush=True,
            )


def release_sdk_directory(root):
    sdk = root / "SDK"
    legacy = root / "Kit"
    return legacy if not filesystem_path(sdk).exists() and filesystem_path(legacy).is_dir() else sdk


def publish(config: dict, destination: Path) -> None:
    """Publish one offline author SDK from the matching game releases and cook project."""
    bundle = Path(config["bundle"]).resolve(strict=True)
    release_root = Path(config["releases"]).resolve(strict=True)
    project = Path(config["cookProject"]).resolve(strict=True)
    toolchains = Path(config["toolchains"]).resolve(strict=True)
    destination = destination.resolve()
    require(
        not destination.exists()
        and all(
            not destination.is_relative_to(source) for source in (bundle, release_root, project.parent, toolchains)
        ),
        "Publish the author SDK to a fresh directory outside its inputs.",
    )
    require(project.is_file() and project.suffix == ".uproject", "Supply the game SDK's distributable cook project.")
    sdk = read_json(bundle / "Manifest.json")
    host = sdk["editor"]["platform"]
    kind = local_package_kind(host)
    matrix = package_targets(kind)
    contract = sdk_contract_path(bundle / "Contract")
    sdk_contract = read_json(contract)
    common = {"sdkVersion": sdk["sdkVersion"]}
    game_target = None
    minimums = {}
    releases = {}
    for name, spec in matrix.items():
        prepared = release_root / name
        kit = release_sdk_directory(prepared)
        game = read_json(kit / "GameRelease.json")
        cook_data = prepared / "Cook.json"
        info = read_json(cook_data if cook_data.is_file() else prepared / "Node.json")
        check_release(name, game, common)
        require(info["project"] == project.name, f"{name}: the cook project name differs from the game release.")
        require(
            game_target is None or game_target == info["gameTarget"],
            f"{name}: a different game target was used for this release.",
        )
        game_target = info["gameTarget"]
        registry = kit / "Releases" / game["baseReleaseVersion"] / spec[2] / "AssetRegistry.bin"
        require(registry.is_file(), f"{name}: missing base game AssetRegistry.bin.")
        require(read_json(sdk_contract_path(kit)) == sdk_contract, f"{name}: different game SDK contract.")
        if spec[0] == "Mac":
            minimums[name] = info["macMinimum"]
        common = game
        releases[name] = kit

    require(re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", game_target), "Invalid game target name.")
    if kind == "windows-linux":
        windows_toolchain_paths(toolchains)
    else:
        apple_source = xcode_source(toolchains / "Xcode.json")

    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".author-", dir=destination.parent) as tmp:
        incoming = Path(tmp) / "Author"
        shutil.copytree(filesystem_path(bundle / "Plugins"), filesystem_path(incoming / "Plugins"), symlinks=True)
        resources = incoming / "Plugins/ModDevelopmentSDKEditor/Resources"
        require((resources / "Package.py").is_file(), "Rebuild the game SDK with the local packaging Editor plugin.")
        sdk_build_tool(resources.parent, host)
        shutil.copyfile(filesystem_path(contract), filesystem_path(resources / "SDKContract.json"))
        data = resources / "Packaging"
        data.mkdir()
        mirror(project, data / "CookProject", True)
        for name, kit in releases.items():
            target = data / "Targets" / name
            shutil.copytree(filesystem_path(kit / "Releases"), filesystem_path(target / "Releases"))
            shutil.copyfile(filesystem_path(kit / "GameRelease.json"), filesystem_path(target / "GameRelease.json"))
        shutil.copytree(filesystem_path(bundle / "Native"), filesystem_path(data / "Native"))
        installed_toolchains = data / "Toolchains"
        installed_toolchains.mkdir()
        if kind == "windows-linux":
            for folder in ("Windows", "Linux"):
                shutil.copytree(filesystem_path(toolchains / folder), filesystem_path(installed_toolchains / folder))
        else:
            (installed_toolchains / "Xcode.json").write_bytes(encode(apple_source))
        (resources / "PackagingSDK.json").write_bytes(
            encode(
                {
                    "format": "UMF.ModPackagingSDK",
                    "schemaVersion": 1,
                    "kind": kind,
                    "sdkVersion": sdk["sdkVersion"],
                    "project": project.name,
                    "gameTarget": game_target,
                    "macMinimums": minimums,
                }
            )
        )
        incoming.rename(destination)
    print(f"Local author SDK: {destination}", flush=True)


def main(argv: list[str]) -> int:
    """Prepare or publish game release data on a game developer's machine."""
    try:
        match argv:
            case ["prepare", config, directory]:
                prepare(read_json(Path(config)), Path(directory).resolve())
            case ["publish", config, directory]:
                publish(read_json(Path(config)), Path(directory))
            case _:
                raise ValueError("Use Worker.py prepare <game.json> <release-root> or publish <sdk.json> <directory>.")
    except Exception as exc:
        print(exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
