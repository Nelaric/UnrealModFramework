# Copyright (c) 2026 Nelaric Contributors
"""Exercise ModTool's portable metadata commands without starting UnrealBuildTool."""

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from CI.native_cases import run_cases

SOURCE_COMMIT = "1" * 40
ENGINE_COMMIT = "2" * 40


def encoded(data):
    return (json.dumps(data, indent=2) + "\n").encode()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def variant(name, architecture, platform="Win64"):
    return {"name": name, "platform": platform, "configuration": "Development", "architecture": architecture}


def metadata_generator_version():
    # Synthetic bundles use the same generator identity as the ModTool build.
    tools = Path(__file__).resolve().parents[1] / "UnrealPlugins/ModFramework/Tools"
    source = tools / "Source/HostBuild/Unreal/MetadataBundle.cpp"
    match = re.search(
        r'^constexpr const char\* Generator = "([^"]+)";',
        source.read_text(encoding="utf-8-sig"),
        re.MULTILINE,
    )
    if match is None:
        raise ValueError("Cannot find the metadata generator version in MetadataBundle.cpp.")
    return match.group(1)


def game_consumers(name, platform, arch):
    """Desktop builds use the producer architecture. Device builds use ARM64."""
    consumers = [variant(name, arch, platform)]
    for device in ("IOS", "Android"):
        for config in ("Development", "Shipping"):
            consumers.append(variant(name, "arm64", device) | {"configuration": config})
    return consumers


def make_bundle(project, bundle, platform, config):
    project.mkdir()
    (project / "Config").mkdir()
    (project / "Content").mkdir()
    project_path = project / "Test.uproject"
    project_path.write_bytes(encoded({"FileVersion": 3}))
    asset = project / "Content/BP.uasset"
    asset.write_bytes(b"fixture bytes")
    source = "Project/Test.uproject"
    asset_path = "Project/Content/BP.uasset"
    payloads = {
        "options.json": {"Project": source, "SchemaVersion": 0, "Options": {}, "FunctionRedirects": []},
        "blueprints.json": {
            "format": "UMF.BlueprintExports",
            "schemaVersion": 0,
            "inputs": [asset_path],
            "types": [
                {
                    "asset": "/Game/BP.BP",
                    "typeId": "probe",
                    "module": "Fixture",
                    "extensions": [],
                    "apis": [],
                    "class": "/Game/BP.BP_C",
                    "file": asset_path,
                }
            ],
        },
        "inputs.json": {
            "sources": {source: digest(project_path.read_bytes())},
            "assets": {asset_path: digest(asset.read_bytes())},
            "assetInventory": {asset_path: digest(asset.read_bytes())},
            "targetTypes": {"Test": "Game", "TestEditor": "Editor"},
            "configRoots": sorted({path.rsplit("/", 1)[0] for path in config}),
            "config": config,
        },
    }
    targets = [variant("TestEditor", "x64", platform), *game_consumers("Test", platform, "x64")]
    hashes = {}
    bundle.mkdir()
    for name, payload in payloads.items():
        data = encoded(payload)
        (bundle / name).write_bytes(data)
        hashes[name] = digest(data)
    (bundle / "manifest.json").write_bytes(
        encoded(
            {
                "format": "UMF.MetadataBundle",
                "schemaVersion": 0,
                "generatorVersion": metadata_generator_version(),
                "project": source,
                "sourceCommit": SOURCE_COMMIT,
                "engine": {"major": 5, "minor": 6, "patch": 1, "upstreamCommit": ENGINE_COMMIT},
                "producer": variant("TestEditor", "x64", platform),
                "consumers": targets,
                "payloads": hashes,
            }
        )
    )


def check_missing_plugin_config(modtool, engine, project, platform, snapshot):
    """A plugin's first config file must invalidate an existing local bundle."""
    snapshot.mkdir()
    config = engine / "Plugins/Runtime/Fixture/Config"
    config.parent.mkdir(parents=True)
    editor = variant("TestEditor", "x64", platform)
    request = {
        "format": "UMF.NativeBuildMetadata",
        "schemaVersion": 0,
        "project": str(project / "Test.uproject"),
        "engine": str(engine),
        "editor": editor,
        "target": editor,
        "types": {"TestEditor": "Editor"},
        "snapshot": str(snapshot),
    }

    def process(phase):
        path = snapshot / "request.json"
        path.write_bytes(encoded(request | {"phase": phase}))
        result = subprocess.run(
            [modtool, "build", "process-native-metadata", "--request", path], capture_output=True, text=True
        )
        assert result.returncode == 0, result.stderr
        return json.loads(result.stdout)

    request["before"] = process("capture")
    (snapshot / "MetadataOptions.json").write_bytes(
        encoded({"SchemaVersion": 0, "ConfigRoots": [str(config)], "FunctionRedirects": [], "Options": {}})
    )
    (snapshot / "BlueprintExports.json").write_bytes(
        encoded({"format": "UMF.BlueprintExports", "schemaVersion": 0, "inputs": [], "types": []})
    )
    assert process("import")["ready"]
    assert process("reuse")["ready"]
    config.mkdir()
    (config / "DefaultFixture.ini").write_text(
        '[CoreRedirects]\n+FunctionRedirects=(OldName="x",NewName="y")\n', encoding="utf-8"
    )
    assert not process("reuse")["ready"], "New plugin configuration did not invalidate metadata"


def exercise(modtool, root, platform):
    engine = root / "SDK/Engine"
    ubt = engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll"
    ubt.parent.mkdir(parents=True)
    ubt.write_bytes(b"not executable")
    (engine / "Build").mkdir()
    (engine / "Build/Build.version").write_bytes(encoded({"MajorVersion": 5, "MinorVersion": 6, "PatchVersion": 1}))
    ini_path = "Plugins/Editor/ConsoleVariablesEditor/Config/DefaultConsoleVariables.ini"
    plugin_ini = engine / ini_path
    plugin_ini.parent.mkdir(parents=True)
    redirect = (
        '(OldName="/Script/ConsoleVariablesEditor.ConsoleVariablesAsset",'
        'NewName="/Script/ConsoleVariablesEditorRuntime.ConsoleVariablesAsset")'
    )
    class_redirect = f"[CoreRedirects]\n+ClassRedirects={redirect}\n"
    plugin_ini.write_text(class_redirect, encoding="utf-8")
    producer = root / "EditorProject"
    bundle = root / "Metadata"
    make_bundle(
        producer,
        bundle,
        platform,
        {f"Engine/{ini_path}": digest(f"coreredirects:+classredirects={redirect}\n".encode())},
    )
    consumer = root / "GameProject"
    shutil.copytree(producer, consumer)
    check_missing_plugin_config(modtool, engine, producer, platform, root / "Snapshot")
    consumer_platform = "Android" if platform == "Linux" else "IOS"
    args = [
        "--engine",
        engine,
        "--project",
        consumer / "Test.uproject",
        "--target",
        "Test",
        "--platform",
        consumer_platform,
        "--configuration",
        "Development",
        "--architecture",
        "arm64",
        "--source-commit",
        SOURCE_COMMIT,
        "--engine-commit",
        ENGINE_COMMIT,
        "--metadata-bundle",
        bundle,
    ]

    def verify(expected=None, **overrides):
        options = args.copy()
        for key, value in overrides.items():
            options[options.index("--" + key.replace("_", "-")) + 1] = value
        result = subprocess.run([modtool, "build", "validate-metadata", *options], capture_output=True, text=True)
        if expected is None:
            if result.returncode:
                raise AssertionError(result.stderr)
        elif result.returncode != 1 or expected not in result.stderr:
            raise AssertionError(f"Expected metadata rejection {expected!r}, got {result.returncode}: {result.stderr}")

    editor = {"target": "TestEditor", "platform": platform, "architecture": "x64"}
    verify(**editor)
    verify(platform=platform, architecture="x64")
    for device in ("Android", "IOS"):
        verify(platform=device)
        verify(platform=device, configuration="Shipping")
    verify("does not cover", platform="Android", architecture="x64")
    verify("does not cover", platform="LinuxArm64")
    verify("does not cover", platform="Win64")
    imported = subprocess.run([modtool, "build", "import-metadata", *args], capture_output=True, text=True)
    assert imported.returncode == 0 and not imported.stdout, imported.stderr
    local = consumer / "Intermediate/ModTools/ModHeaderTool/HostTargets/Test" / consumer_platform
    local = local / "Development/arm64/Metadata"
    assert (local / "bundle.sha256").read_text(encoding="utf-8").strip() == digest(
        (bundle / "manifest.json").read_bytes()
    )
    options_snapshot = json.loads((local / "MetadataOptions.json").read_bytes())
    assert Path(options_snapshot["Project"]).samefile(consumer / "Test.uproject")
    plugin_ini.write_text(class_redirect.replace("EditorRuntime", "OtherRuntime"), encoding="utf-8")
    verify("Target configuration differs", **editor)
    verify("Target configuration differs")
    for operator in ("", "+", ".", "-", "!"):
        value = "ClearArray" if operator == "!" else '(OldName="x",NewName="y")'
        plugin_ini.write_text(class_redirect + f"{operator}FuNcTiOnReDiReCtS={value}\n", encoding="utf-8")
        verify("Target-specific configuration", **editor)
    plugin_ini.write_text(class_redirect + "[ModExportMetadata]\n+APIPermissions=Local\n", encoding="utf-8")
    verify("Target-specific configuration", **editor)
    plugin_ini.write_text(class_redirect, encoding="utf-8")
    user = consumer / "Config/UserGame.ini"
    user.write_text("[View]\nLayout=Local\n", encoding="utf-8")
    verify()
    user.write_text("[ModExportMetadata]\n+APIPermissions=Local\n", encoding="utf-8")
    verify("Target-specific configuration")
    user.unlink()
    verify("does not match", source_commit="0" * 40)
    verify("does not cover", platform="Mac")
    verify("manifest.json", metadata_bundle=root)
    options = bundle / "options.json"
    options_bytes = options.read_bytes()
    options.write_bytes(options_bytes + b" ")
    verify("payload integrity")
    options.write_bytes(options_bytes)
    asset = consumer / "Content/BP.uasset"
    asset.write_bytes(b"changed")
    verify("Blueprint discovery inputs have changed")
    asset.write_bytes((producer / "Content/BP.uasset").read_bytes())
    added = consumer / "Content/NewBlueprint.uasset"
    added.write_bytes(b"new export candidate")
    verify("Blueprint discovery inputs have changed")
    added.unlink()
    verify()
    (engine / "Config").mkdir()
    (engine / "Config/BaseEngine.ini").write_text(
        '[CoreRedirects]\n+FunctionRedirects=(OldName="x",NewName="y")\n', encoding="utf-8"
    )
    verify("Target configuration differs")
    (consumer / "Config/DefaultGameMod.ini").write_text(
        "[ModExportMetadata]\n+APIPermissions=Changed\n", encoding="utf-8"
    )
    verify("Metadata is stale")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: test_metadata_bundle.py MOD_TOOL")
    temp_root = tempfile.gettempdir()
    # The imported target path can exceed MAX_PATH under a sandbox's temporary directory.
    if os.name == "nt":
        temp_root = "\\\\?\\" + temp_root
    with tempfile.TemporaryDirectory(prefix="umf-metadata-", dir=temp_root) as directory:
        executable = Path(sys.argv[1]).resolve(strict=True)
        run_cases(
            [
                ("Win64", exercise, executable, Path(directory) / "Windows", "Win64"),
                ("Linux", exercise, executable, Path(directory) / "Linux", "Linux"),
            ]
        )
    print("Portable metadata and rejection checks passed")
