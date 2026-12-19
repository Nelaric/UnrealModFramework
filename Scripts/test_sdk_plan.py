# Copyright (c) 2026 Nelaric Contributors

import argparse
import json
import os
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from CI.development import json_object as read_json
from CI.development import require, write_json
from CI.development import sha256 as file_sha


def fixture(root):
    host = {"Windows": "Win64", "Linux": "Linux", "Darwin": "Mac"}[platform.system()]
    arch = "arm64" if platform.machine().lower() in {"aarch64", "arm64"} else "x64"
    if host == "Linux" and arch == "arm64":
        host = "LinuxArm64"
    target = {"target": "ExampleEditor", "platform": host, "architecture": arch, "configuration": "Development"}
    intermediate = root / "Intermediate/ModTools/ModHeaderTool"
    variant = Path(host) / "Development" / arch
    native = {"contractHash": "a" * 64, "projectionHash": "b" * 64, "nativeABIHash": "c" * 64}
    scope = {"status": "Complete"}
    adapter = root / "EditorBindings"
    adapter.mkdir()
    header_source = (
        Path(__file__).resolve().parents[1]
        / "UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModBP/Authoring/Adapter.h"
    )
    shutil.copy2(header_source, adapter)
    resources = adapter / "Resources"
    resources.mkdir()
    (resources / "bindings.json").write_text("{}", encoding="utf-8")
    authoring = {"Blueprint": {"directory": str(adapter), "adapter": "Mod::Editor::FBlueprintAuthoring"}}
    source = intermediate / "Generated/ExampleEditor" / variant
    lifecycle = "Contract/ModLifecycle.json"
    connection = "Contract/ClientABI.json"
    contract_path = "Contract/Example.sdkcontract.json"
    client = "Client/ExampleModClient/ExampleModClient.modclient.cpp"
    header = "SDK/Public/Example.h"
    write_json(source / lifecycle, {"schemaVersion": 0})
    contract = (
        scope
        | native
        | {
            "format": "UMF.SdkContract",
            "schemaVersion": 0,
            "unresolvedTypeCount": 0,
            "adapterABI": "ContextHandlesV0",
            "sdkCallVersion": 1,
            "blueprintBehaviorVersion": 0,
            "connectionDescriptor": connection,
            "types": [],
            "apis": [],
            "modLifecycle": {
                "resource": lifecycle,
                "module": "ModEnv",
                "schemaVersion": 0,
                "resourceHash": file_sha(source / lifecycle),
            },
            "extensions": [
                {
                    "id": "event/example/changed",
                    "kind": "Event",
                    "scope": "World",
                    "thread": "GameThread",
                    "inputType": "int32",
                    "resultType": "void",
                    "signatureHash": "d" * 64,
                }
            ],
        }
    )
    contract["catalog"] = {
        "version": 1,
        "types": contract["types"],
        "operations": [],
        "channels": contract["extensions"],
        "services": [],
    }
    write_json(source / contract_path, contract)
    write_json(
        source / connection,
        scope
        | native
        | {
            "format": "UMF.ClientABI",
            "schemaVersion": 0,
            "adapterABI": "ContextHandlesV0",
            "sdkCallVersion": 1,
            "abiVersion": 0,
            "clientOwnerModule": "ExampleModClient",
            "connections": [],
            "apis": [],
        },
    )
    for name, content in ((client, "// Client fixture\n"), (header, "#pragma once\n")):
        path = source / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")
    public = [
        {"path": path, "role": role, "contentHash": file_sha(source / path)}
        for path, role in (
            (contract_path, "Contract"),
            (connection, "Contract"),
            (lifecycle, "SdkResource"),
            (header, "SdkHeader"),
            (client, "ClientSource"),
        )
    ]
    public[-1]["ownerModule"] = "ExampleModClient"
    generation = (
        scope
        | native
        | target
        | {
            "format": "UMF.GeneratedArtifacts",
            "schemaVersion": 0,
            "purpose": "Host",
            "authoring": authoring,
            "unresolvedTypeCount": 0,
            "outputLayout": "Flat",
            "generationId": "e" * 64,
            "generatedFiles": public,
            "requiredSymbols": [],
            "compilationUnits": [{"source": client, "role": "ClientSource", "ownerModule": "ExampleModClient"}],
        }
    )
    project = root / "Example.uproject"
    write_json(project, {"FileVersion": 3})
    write_json(root / "UnrealEditor.modules", {"BuildId": "Example"})
    engine = root / "PlanEngine"
    write_json(engine / "Binaries" / host / "UnrealEditor.modules", {"BuildId": "Example"})
    runtime = {"Win64": "win", "Mac": "mac", "Linux": "linux", "LinuxArm64": "linux"}[host] + "-" + arch
    dotnet = "dotnet.exe" if host == "Win64" else "dotnet"
    for item in (
        engine / "Binaries/DotNET/AutomationTool/AutomationTool.dll",
        engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll",
        engine / "Binaries/ThirdParty/DotNet/8.0.300" / runtime / dotnet,
    ):
        item.parent.mkdir(parents=True)
        item.write_bytes(b"SDK plan checks this fixture's file identity.")
    game = intermediate / "Generated/Example" / variant
    backends = {name: "Pak" for name in ("Win64", "Linux", "Mac", "IOS", "Android")}
    shutil.copytree(source, game)
    for name, target_type, directory in (("Example", "Game", game), ("ExampleEditor", "Editor", source)):
        manifest = directory / "Example.generated-artifacts.json"
        write_json(manifest, generation | {"target": name})
        record = intermediate / "HostTargets" / name / variant
        write_json(record / "Target.json", {"target": {"type": target_type}, "game": {"modBackends": backends}})
        write_json(
            record / "watch.json",
            {
                "format": "UMF.ModHostContextSet",
                "schemaVersion": 0,
                "project": str(project),
                "engineDirectory": str(engine),
                "generatedManifest": str(manifest),
                "contexts": {},
            },
        )
    settings = root / "Config/DefaultGameMod.ini"
    settings.parent.mkdir(exist_ok=True)
    settings.write_text(
        "[ModExportMetadata]\n+APIPermissions=ScoreWrite\n\n[ModSDK]\nPluginName=ExampleSdk\nSDKVersion=1.0.0\n",
        encoding="utf-8",
    )
    return settings, source, header


def command(modtool, *arguments, error=""):
    environment = dict(os.environ)
    environment.pop("UE_USE_SYSTEM_DOTNET", None)
    result = subprocess.run([modtool, "sdk", *arguments], env=environment, capture_output=True, text=True)
    if error:
        require(result.returncode == 1 and error in result.stderr, f"Expected {error}: {result.stderr}")
        return None
    require(result.returncode == 0, result.stderr)
    return json.loads(result.stdout)


def check_bundle(modtool, root):
    bundle = root / "bundle"
    contract = bundle / "Contract/SdkContract.json"
    write_json(contract, {"format": "UMF.SdkContract", "schemaVersion": 0})
    relative = Path("Plugins", *["precompiled-module-" + str(index) * 30 for index in range(5)], "Artifact.obj")
    deep = bundle / relative
    if os.name == "nt":
        deep = Path("\\\\?\\" + str(deep.absolute()))
    deep.parent.mkdir(parents=True)
    deep.write_bytes(b"UE intermediate file")
    manifest = {
        "format": "UMF.ModSdkBundle",
        "schemaVersion": 0,
        "sdkVersion": "1.0.0",
        "inputFingerprint": "f" * 64,
        "capabilities": {},
        "files": [
            {"path": contract.relative_to(bundle).as_posix(), "contentHash": file_sha(contract)},
            {"path": relative.as_posix(), "contentHash": file_sha(deep)},
        ],
    }
    try:
        write_json(bundle / "Manifest.json", manifest)
        inspection = command(modtool, "inspect-bundle", "--bundle", bundle)
        require(
            inspection["valid"] and inspection["inputFingerprint"] == manifest["inputFingerprint"],
            "SDK inspection did not report the bundle identity",
        )
    finally:
        deep.unlink()
        for directory in deep.parents[: len(relative.parts) - 1]:
            directory.rmdir()


def editor_image(host, arm64):
    # A header fixture for native image inspection. The generated file is never loaded.
    if host in {"Linux", "LinuxArm64"}:
        header_size = 64
        segment_size = 56
        image_size = header_size + segment_size
        image = bytearray(image_size)
        image[:7] = b"\x7fELF\x02\x01\x01"
        struct.pack_into("<HHI", image, 16, 3, 183 if arm64 else 62, 1)
        struct.pack_into("<Q", image, 32, header_size)
        struct.pack_into("<HHH", image, 52, header_size, segment_size, 1)
        # A single read-only PT_LOAD segment covers the ELF and program headers.
        struct.pack_into("<IIQQQQQQ", image, header_size, 1, 4, 0, 0, 0, image_size, image_size, 4096)
        return image

    image = bytearray(96)
    if host == "Win64":
        image[:2] = b"MZ"
        struct.pack_into("<I", image, 60, 64)
        struct.pack_into("<4sH14xHHH", image, 64, b"PE\0\0", 0xAA64 if arm64 else 0x8664, 2, 0x2002, 0x20B)
    else:
        struct.pack_into("<IIII", image, 0, 0xFEEDFACF, 0x0100000C if arm64 else 0x01000007, 0, 6)
    return image


def check_editor_replacement(modtool, root, editor):
    engine = root / "Engine"
    write_json(engine / "Build/Build.version", {"MajorVersion": 5, "MinorVersion": 6})
    uat = engine / "Binaries/DotNET/AutomationTool/AutomationTool.dll"
    ubt = engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll"
    write_json(uat, {})
    ubt.parent.mkdir(parents=True)
    image = editor_image(editor["platform"], editor["architecture"] == "arm64")
    ubt.write_text(
        f"""import json
import sys
from pathlib import Path

project = Path(next(arg.removeprefix("-Project=") for arg in sys.argv if arg.startswith("-Project=")))
target_rules = (project.parent / "Source" / f"{{sys.argv[1]}}.Target.cs").read_text(encoding="utf-8")
if ("DefaultBuildSettings = BuildSettingsVersion.Latest;" not in target_rules
        or "IncludeOrderVersion = EngineIncludeOrderVersion.Latest;" not in target_rules):
    raise SystemExit("The SDK Editor target must use the current engine's build settings and include order.")

plugin = Path(next(arg.removeprefix("-Plugin=") for arg in sys.argv if arg.startswith("-Plugin="))).parent
binaries = plugin / "Binaries" / sys.argv[2]
binaries.mkdir(parents=True)
(plugin / "Intermediate").mkdir()
module = "UnrealEditor-DevelopmentEditor.bin"
(binaries / module).write_bytes(bytes.fromhex("{image.hex()}"))
(binaries / "UnrealEditor.modules").write_text(
    json.dumps({{"BuildId": "Example", "Modules": {{"DevelopmentEditor": module}}}}), encoding="utf-8")
""",
        encoding="utf-8",
    )

    def build(output):
        return subprocess.run(
            [
                str(modtool),
                "sdk",
                "build-editor-plugin",
                "--package",
                str(output),
                "--dotnet",
                sys.executable,
                "--automation-tool",
                str(uat),
                "--editor-modules",
                str(root / "UnrealEditor.modules"),
                "--architecture",
                editor["architecture"],
            ],
            capture_output=True,
            text=True,
        )

    package = root / "ModDevelopmentSDKEditor"
    descriptor = package / "ModDevelopmentSDKEditor.uplugin"
    first = build(package)
    require(first.returncode == 0 and descriptor.is_file(), first.stderr)
    tool_dir = package / "Binaries/ThirdParty/ModTool" / editor["platform"]
    packaged = tool_dir / ("ModTool.exe" if os.name == "nt" else "ModTool")
    require(
        packaged.is_file()
        and file_sha(packaged) == file_sha(modtool)
        and (tool_dir / "Licenses/Taskflow.LICENSE").is_file()
        and not (package / "Binaries/ThirdParty/ModSDKTool").exists(),
        "The authoring package must carry one unified tool and its Taskflow license.",
    )
    previous = package / "previous.txt"
    previous.write_text("previous artifact", encoding="utf-8")

    second = build(package)
    require(
        second.returncode == 0 and descriptor.is_file() and not previous.exists(),
        f"Expected the rebuilt package to replace the whole previous directory: {second.stderr}",
    )

    previous.write_text("retained artifact", encoding="utf-8")
    ubt.write_text("raise SystemExit(23)\n", encoding="utf-8")
    failure = build(package)
    require(
        failure.returncode != 0
        and "SDK Editor build failed" in failure.stderr
        and descriptor.is_file()
        and previous.read_text(encoding="utf-8") == "retained artifact",
        f"Expected the previous package to survive a failed rebuild: {failure.stderr}",
    )

    unrelated = root / "unrelated"
    unrelated.mkdir()
    guard = build(unrelated)
    require(
        guard.returncode != 0 and "Refusing to replace" in guard.stderr and unrelated.is_dir(),
        f"Expected an unrelated destination to be rejected: {guard.stderr}",
    )


def main():
    parser = argparse.ArgumentParser(
        description="Test native SDK planning, validation, and authoring plugin publication"
    )
    parser.add_argument("modtool", type=Path)
    modtool = parser.parse_args().modtool.resolve(strict=True)
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        settings, source, header = fixture(root)
        plan = ("plan-bundle", "--project", root / "Example.uproject")
        first = command(modtool, *plan)
        require(
            first == command(modtool, *plan)
            and first["status"] == "Planned"
            and len(first["publicHeaders"]) == 1
            and {target["target"] for target in first["targets"]} == {"Example", "ExampleEditor"},
            "SDK plan is inconsistent with the project's generated inputs",
        )
        require(set(first["authoring"]) == {"Blueprint"}, "The SDK plan must use only the registered executors")
        binding = first["authoring"]["Blueprint"]
        require(
            binding["executorVersion"] == binding["sdkCallVersion"] == 1
            and binding["resources"].startswith("Resources/Authoring/")
            and not Path(binding["resources"]).is_absolute(),
            "Author tools must use the v1 contract and relocatable paths",
        )
        resource = root / "EditorBindings/Resources/bindings.json"
        resource.write_text('{"changed":true}', encoding="utf-8")
        require(
            first["inputFingerprint"] != command(modtool, *plan)["inputFingerprint"],
            "Changing an enabled authoring resource must invalidate the SDK fingerprint",
        )
        resource.write_text("{}", encoding="utf-8")
        output = root / "Intermediate/ModTools/ModSDKTool/ExampleSdk/1.0.0"
        require(
            Path(first["outputDirectory"]).resolve() == output.resolve(),
            "The SDK output must follow the project convention",
        )
        original = settings.read_text(encoding="utf-8")
        settings.write_text(original + "TimeoutSeconds=1\n", encoding="utf-8")
        command(modtool, *plan, error="Config/DefaultGameMod.ini [ModSDK] accepts PluginName")
        settings.write_text(original + "NativeNamespace=Changed\n", encoding="utf-8")
        command(modtool, *plan, error="changed the native namespace")
        settings.unlink()
        editor_record = (
            root
            / "Intermediate/ModTools/ModHeaderTool/HostTargets/ExampleEditor"
            / first["editor"]["platform"]
            / "Development"
            / first["editor"]["architecture"]
            / "Target.json"
        )
        write_json(
            editor_record,
            read_json(editor_record)
            | {
                "game": read_json(editor_record)["game"]
                | {"projectId": "{9DF3B053-91E5-4F56-89DF-2C7A161ED326}", "version": "3.4.5"}
            },
        )
        defaults = command(modtool, *plan)
        require(
            defaults == command(modtool, *plan)
            and defaults["sdkVersion"] == "0.0.0"
            and defaults["game"]["version"] == "3.4.5"
            and defaults["development"]
            and defaults["pluginName"] == "GameModSDK_9df3b05391e54f5689df2c7a161ed326"
            and Path(defaults["outputDirectory"]).name == defaults["inputFingerprint"],
            "A missing SDK config must yield a stable plugin name and fingerprint-addressed output",
        )
        settings.write_text("[ModSDK]\nPluginName=CustomSdk\n", encoding="utf-8")
        override = command(modtool, *plan)
        require(
            override["pluginName"] == "CustomSdk" and override["development"],
            "The explicit name should override the default without requiring a release version",
        )
        settings.write_text(original, encoding="utf-8")
        contract_file = source / "Contract/Example.sdkcontract.json"
        contract_text = contract_file.read_bytes()
        write_json(contract_file, read_json(contract_file) | {"schemaVersion": 2})
        command(modtool, *plan, error="Unsupported format or schemaVersion for UMF.SdkContract")
        contract_file.write_bytes(contract_text)
        (source / header).write_text("changed", encoding="utf-8")
        command(modtool, *plan, error="Duplicate or changed generated input")
        check_bundle(modtool, root)
        check_editor_replacement(modtool, root, first["editor"])
    print("SDK plan, manifest, and editor package checks passed.")


if __name__ == "__main__":
    main()
