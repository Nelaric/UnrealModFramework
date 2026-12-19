#!/usr/bin/env python3
# Copyright (c) 2026 Nelaric Contributors
"""Cross-compile a generated ChangeHealth Hook and check the link against the original object."""

import argparse
import json
import os
import platform as host_platform
import shutil
import subprocess
import sys
import tempfile
from itertools import combinations
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# Import the plugin's verification helper when invoked directly from Scripts/.
sys.path.insert(0, str(ROOT / "UnrealPlugins"))
from CI.native_cases import run_cases  # noqa: E402
from ModFramework.Tools.verify_macho_hooks import verify_target  # noqa: E402
from test_metadata_bundle import (  # noqa: E402
    ENGINE_COMMIT,
    SOURCE_COMMIT,
    digest,
    encoded,
    game_consumers,
    metadata_generator_version,
    variant,
)

EXPORT_HEADERS = ROOT / "UnrealPlugins/ModFramework/Source/Runtime/ExportMetadata/Public"
MOD_HOST = EXPORT_HEADERS.parents[1] / "ModHost"
AUTHORING = {
    "Blueprint": {"directory": str(MOD_HOST / "ModBP/Authoring"), "adapter": "Mod::Editor::FBlueprintAuthoring"},
    "Wasm": {"directory": str(MOD_HOST / "ModWASM/Authoring"), "adapter": "Mod::Editor::FWasmAuthoring"},
}


def write_json(path, document):
    path.write_text(json.dumps(document), encoding="utf-8")
    return str(path)


def run(arguments, **kwargs):
    return subprocess.run(arguments, check=True, **kwargs)


def generate_command(modtool, request):
    return [modtool, "header", "generate", "--request", request]


def scan_command(modtool, project, options):
    return [modtool, "header", "scan", "--project", project, "--metadata-options", options]


def write_hook_options(root, project):
    groups = (
        "APIScopes APIThreads APIPermissions EventSourceScopes EventPublishRules "
        "HookStages HookOperations ExtensionAuthorities"
    ).split()
    choices = {group: [] for group in groups}
    choices.update(
        HookStages=["Pre", "On", "Post"],
        HookOperations=["ModifyInputs", "Cancel", "Replace"],
        ExtensionAuthorities=["Any", "Server"],
    )
    return write_json(
        root / "Options.json",
        {
            "SchemaVersion": 0,
            "Project": project,
            "Options": choices,
            "ConfigRoots": [],
            "InputFiles": [],
            "Inputs": {},
            "FunctionRedirects": [],
        },
    )


def verify_source_watch(root, modtool):
    root.mkdir()
    project = write_json(root / "Game.uproject", {})
    options = write_hook_options(root, project)
    module = root / "Source/Game"
    module.mkdir(parents=True)
    (module / "Game.Build.cs").touch()
    (module / "Unit.cpp").write_text("MOD_EXPORT_HOOK()\n", encoding="utf-8")

    report = json.loads(run(scan_command(modtool, project, options), capture_output=True).stdout)
    assert report["ScannedFileCount"] == 1, report
    assert [entry["Macro"] for entry in report["Exports"]] == ["MOD_EXPORT_HOOK"], report
    manifest = write_json(
        root / "Generated.json",
        {
            "format": "UMF.GeneratedArtifacts",
            "schemaVersion": 0,
            "status": "Complete",
            "watchedDirectories": [watch for watch in report["WatchedDirectories"] if watch["kind"] == "Source"],
            "inputFiles": [],
        },
    )
    watches = write_json(
        root / "watch.json",
        {"format": "UMF.ModHostContextSet", "schemaVersion": 0, "generatedManifest": manifest},
    )
    refresh = [modtool, "build", "refresh-generation-watches", "--contexts", watches]
    stamp = root / ".mht-watch.stamp"
    run(refresh, capture_output=True)
    assert not stamp.exists()
    (module / "Extra.h").touch()
    run(refresh, capture_output=True)
    assert stamp.is_file()


def verify_in_process_hooks(root, args):
    module = root / "Source/Game"
    module.mkdir(parents=True)
    (root / "Config").mkdir()
    (module / "Game.Build.cs").touch()
    project = write_json(root / "Game.uproject", {})
    options = write_hook_options(root, project)
    units, reflection, commands = [], [], []
    flags = [
        "--target=x86_64-unknown-linux-gnu",
        "-I" + EXPORT_HEADERS.as_posix(),
        "-std=c++20",
        "-ffreestanding",
        "-DUE_TARGET_NAME=Game",
        '-DUE_MODULE_NAME="Game"',
        "-DUE_BUILD_DEVELOPMENT=1",
        "-DUBT_COMPILED_PLATFORM=Linux",
    ]
    for name in ("Alpha", "Beta"):
        header = module / f"{name}.h"
        source = module / f"{name}.cpp"
        header.write_text(
            '#pragma once\n#include "ModExportMacros.h"\n'
            f"class A{name} {{ public: MOD_EXPORT_HOOK() float Change(float Delta); }};\n",
            encoding="utf-8",
        )
        source.write_text(
            f'#include "{name}.h"\nfloat A{name}::Change(float Delta) {{ return Delta; }}\n',
            encoding="utf-8",
        )
        units.append(str(source))
        reflection.append(
            {
                "cpp": f"A{name}",
                "module": "Game",
                "path": f"/Script/Game.{name}",
                "file": str(header),
            }
        )
        commands.append(
            {"directory": str(root), "file": str(source), "arguments": [str(args.clang), *flags, "-c", str(source)]}
        )
    database = write_json(root / "compile_commands.json", commands)
    build_input = write_json(
        root / "BuildInput.json",
        {
            "schemaVersion": 0,
            "objectReturnPolicy": "ErrorIfNull",
            "project": project,
            "target": "Game",
            "platform": "Linux",
            "configuration": "Development",
            "architecture": "x64",
            "compilationDatabase": database,
            "analysisArguments": ["-resource-dir=" + str(args.resource_dir)],
            "modules": [{"name": "Game", "sourceDirectory": str(module), "translationUnits": units}],
            "reflection": reflection,
        },
    )
    output = root / "Intermediate/ModTools/ModHeaderTool/Generated/Game/Linux/Development/x64"
    document = {
        "format": "UMF.ModHeaderGenerationRequest",
        "schemaVersion": 0,
        "purpose": "Host",
        "buildInput": build_input,
        "outputDirectory": str(output),
        "libclang": str(args.libclang),
        "metadataOptions": options,
        "lifecycleSource": str(MOD_HOST / "ModEnv/Public"),
        "authoring": AUTHORING,
    }
    request = write_json(root / "Generation.json", document)
    generate = generate_command(args.modtool, request)
    run(generate, capture_output=True)
    manifest = output / "Game.generated-artifacts.json"
    source_map = output / "Diagnostics/HookSources.json"
    before = manifest.read_bytes()
    assert json.loads(before)["authoring"] == AUTHORING
    modified = manifest.stat().st_mtime_ns
    rewritten = source_map.read_bytes()
    assert [Path(entry["source"]).name for entry in json.loads(rewritten)["units"]] == ["Alpha.cpp", "Beta.cpp"]
    run(generate, capture_output=True)
    assert manifest.read_bytes() == before and manifest.stat().st_mtime_ns == modified

    assert source_map.read_bytes() == rewritten
    source_request = write_json(
        root / "HookSourceRequest.json",
        {
            "format": "UMF.HookSourceRequest",
            "schemaVersion": 0,
            "compilationDatabase": database,
            "libclang": str(args.libclang),
            "resourceDirectory": str(args.resource_dir),
            "analysisArguments": ["-resource-dir=" + str(args.resource_dir)],
            "modules": [
                {
                    "owner": "Game",
                    "sources": units,
                    "dispatchers": {
                        "c:@S@AAlpha@F@Change#f#": "AlphaDispatch",
                        "c:@S@ABeta@F@Change#f#": "BetaDispatch",
                    },
                }
            ],
        },
    )
    analyze = [args.modtool, "source", "analyze-hooks", "--request", source_request]
    implicit = json.loads(run(analyze, capture_output=True).stdout)
    explicit = json.loads(run([*analyze, "--hook-mode", "rewrite"], capture_output=True).stdout)
    validation = json.loads(run([*analyze, "--hook-mode", "validate"], capture_output=True).stdout)
    assert implicit == explicit
    sources = {Path(result["source"]).stem: result["code"] for result in implicit}
    assert sources.keys() == {"Alpha", "Beta"}
    for name, code in sources.items():
        assert f"return {name}Dispatch(" in code
    assert validation == [{key: value for key, value in result.items() if key != "code"} for result in implicit]


def prepare_fake_ubt(root):
    engine = root / "Fake Engine"
    (engine / "Source").mkdir(parents=True)
    system = {"win32": "win", "linux": "linux", "darwin": "mac"}[sys.platform]
    architecture = "arm64" if host_platform.machine().lower() in ("arm64", "aarch64") else "x64"
    runtime = engine / f"Binaries/ThirdParty/DotNet/8.0/{system}-{architecture}"
    runtime.mkdir(parents=True)
    if os.name == "nt":
        shutil.copy2(sys.executable, runtime / "dotnet.exe")
        (runtime / "pyvenv.cfg").write_text(f"home = {sys.base_prefix}\n", encoding="utf-8")
        for library in Path(sys.base_prefix).glob("*.dll"):
            shutil.copy2(library, runtime / library.name)
    else:
        (runtime / "dotnet").symlink_to(Path(sys.executable).resolve())
    (engine / "Build").mkdir()
    write_json(engine / "Build/Build.version", {"MajorVersion": 5, "MinorVersion": 6, "PatchVersion": 1})
    ubt = engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll"
    ubt.parent.mkdir(parents=True)
    ubt.write_text(
        r"""import json
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

def file_path(value):
    path = os.path.normpath(value)
    if os.name == "nt" and not path.startswith("\\\\?\\"):
        path = "\\\\?\\" + path
    return Path(path)


options = dict(arg[1:].split("=", 1) for arg in sys.argv[1:] if arg.startswith("-") and "=" in arg)
if options.get("Mode") == "Execute":
    actions = json.loads(file_path(options["Actions"]).read_bytes())["Actions"]
    for action in actions:
        if action["Type"] == "Compile":
            assert not action["bCanExecuteRemotely"] and not action["bCanExecuteInUBA"]
            assert " HookSource=" in action["CommandVersion"]
            program, arguments = action["CommandPath"], action["CommandArguments"]
            if Path(program).stem == "cl-filter":
                _, delimiter, child = arguments.partition(" -- ")
                assert delimiter, arguments
                command = child
            else:
                command = f'"{program}" {arguments}' if os.name == "nt" else [program, *shlex.split(arguments)]
            subprocess.run(command, cwd=action["WorkingDirectory"], check=True)
        elif action["Type"] == "Link":
            assert action["PrerequisiteItems"] == actions[0]["ProducedItems"]
        elif action["Type"] == "PostBuildStep":
            for link in actions:
                if link["Type"] == "Link":
                    for output in link["ProducedItems"]:
                        assert action["PrerequisiteItems"].count(output) == 1, (output, action)
else:
    project = file_path(options["Project"]).parent
    shutil.copyfile(project / "CompileActions.json", file_path(options["WriteOutdatedActions"]))
""",
        encoding="utf-8",
    )
    return engine


def verify_isolated_plugin_mount(root, args):
    project = root / "Game"
    plugin = root / "LinkedPlugin"
    (project / "Plugins").mkdir(parents=True)
    (plugin / "Source").mkdir(parents=True)
    (plugin / "Tools/.tool").mkdir(parents=True)
    descriptor = write_json(project / "Game.uproject", {"FileVersion": 3})
    write_json(plugin / "Probe.uplugin", {"FileVersion": 3})
    (plugin / "Source/Probe.Build.cs").write_text("snapshot probe", encoding="utf-8")
    (plugin / "Tools/.tool/skip").touch()
    mount = project / "Plugins/LinkedPlugin"
    if os.name == "nt":
        run(["cmd.exe", "/d", "/c", "mklink", "/J", mount, plugin], capture_output=True)
    else:
        mount.symlink_to(plugin, target_is_directory=True)
    engine = prepare_fake_ubt(root)
    (engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll").write_text(
        """import stat
import sys
from pathlib import Path

assert "-Mode=QueryTargets" in sys.argv
project = Path(next(arg.removeprefix("-Project=") for arg in sys.argv if arg.startswith("-Project=")))
plugin = project.parent / "Plugins/LinkedPlugin"
assert (plugin / "Probe.uplugin").is_file()
assert (plugin / "Source/Probe.Build.cs").read_bytes() == b"snapshot probe"
assert not (plugin / "Tools/.tool").exists()
assert not plugin.is_symlink()
assert not getattr(plugin.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
print("isolated plugin snapshot verified", file=sys.stderr)
raise SystemExit(31)
""",
        encoding="utf-8",
    )
    scratch = root / "Scratch"
    scratch.mkdir()
    result = subprocess.run(
        [args.modtool, "sdk", "build-development-sdk", "--project", descriptor, "--engine", engine],
        text=True,
        capture_output=True,
        timeout=60,
        env=os.environ | dict.fromkeys(("TEMP", "TMP", "TMPDIR"), str(scratch)),
    )
    assert result.returncode != 0 and "isolated plugin snapshot verified" in result.stderr, result.stderr
    assert (mount / "Tools/.tool/skip").is_file()


def verify_empty_host_finalization(root, modtool):
    root.mkdir()
    project = write_json(root / "Game.uproject", {})
    manifest = root / "Game.generated-artifacts.json"
    batch = {
        "format": "UMF.GeneratedArtifacts",
        "schemaVersion": 0,
        "purpose": "Host",
        "status": "Complete",
        "unresolvedTypeCount": 0,
        "target": "Game",
        "platform": "Win64",
        "configuration": "Development",
        "architecture": "x64",
        "generationId": "a" * 64,
        "contractHash": "a" * 64,
        "projectionHash": "a" * 64,
        "nativeABIHash": "a" * 64,
        "compilationUnits": [
            {"ownerModule": "GameModClient", "role": "ClientSource", "source": "Client/GameModClient.modclient.cpp"}
        ],
    }
    write_json(manifest, batch)
    contexts = write_json(
        root / "contexts.json",
        {
            "format": "UMF.ModHostContextSet",
            "schemaVersion": 0,
            "project": project,
            "engineDirectory": str(root),
            "generatedManifest": str(manifest),
            "contexts": {},
        },
    )
    receipt = write_json(
        root / "Game.target",
        {
            "Project": project,
            "TargetName": "Game",
            "Platform": "Win64",
            "Configuration": "Development",
            "Architecture": "x64",
            "Version": {"BuildId": "1"},
            "BuildProducts": [],
            "Launch": "$(ProjectDir)/Game.exe",
        },
    )
    args = [modtool, "build", "finalize-target", "--contexts", contexts, "--target-receipt", receipt]
    result = json.loads(run(args, capture_output=True).stdout)
    assert result["format"] == "UMF.UbtHostLinkReceipt" and result["binaries"] == []
    batch["compilationUnits"].append(
        {"ownerModule": "Game", "role": "HostBinding", "source": "Host/Game/Game.modhost.cpp"}
    )
    write_json(manifest, batch)
    error = subprocess.run(args, capture_output=True, text=True)
    assert error.returncode == 1 and "UBT products do not identify the owning image for Game" in error.stderr


def verify_direct_host_finalization(root, args):
    # Use actual cross-linked images. A stale generation must fail even when its text exists as data.
    for platform, arch, triple, suffix in (
        ("Win64", "x64", "x86_64-pc-windows-msvc", ".dll"),
        ("Win64", "arm64", "aarch64-pc-windows-msvc", ".dll"),
        ("Linux", "x64", "x86_64-unknown-linux-gnu", ".so"),
        ("LinuxArm64", "arm64", "aarch64-unknown-linux-gnu", ".so"),
        ("Mac", "x64", "x86_64-apple-macos12", ".dylib"),
        ("Mac", "arm64", "arm64-apple-macos12", ".dylib"),
    ):
        directory = root / platform / arch
        directory.mkdir(parents=True)
        project = write_json(directory / "Game.uproject", {})
        generation = "a" * 64
        stale = "b" * 64
        prefix = "UMF_HostBinding_Game_"
        source = directory / "owner.c"
        source.write_text(
            "#ifdef _WIN32\n#define API __declspec(dllexport)\n#else\n"
            '#define API __attribute__((visibility("default")))\n#endif\n'
            f"API int {prefix}{generation}(void) {{ return 1; }}\n"
            f'API const char *unrelated(void) {{ return "{prefix}{stale}"; }}\n'
        )
        image = directory / ("Owner" + suffix)
        flags = {
            "Win64": ["-Wl,/noentry"],
            "Linux": ["-fPIC"],
            "LinuxArm64": ["-fPIC"],
            "Mac": ["-Wl,-platform_version,macos,12.0,12.0"],
        }[platform]
        run([args.clang, "-target", triple, "-fuse-ld=lld", "-shared", "-nostdlib", *flags, source, "-o", image])
        write_json(directory / "Game.modules", {"BuildId": "1", "Modules": {"Game": image.name}})
        batch = {
            "format": "UMF.GeneratedArtifacts",
            "schemaVersion": 0,
            "purpose": "Host",
            "status": "Complete",
            "unresolvedTypeCount": 0,
            "target": "Game",
            "platform": platform,
            "configuration": "Development",
            "architecture": arch,
            "contractHash": generation,
            "projectionHash": generation,
            "nativeABIHash": generation,
            "generationId": generation,
            "compilationUnits": [
                {"ownerModule": "Game", "role": "HostBinding", "source": "Host/Game/Game.modhost.cpp"}
            ],
        }
        manifest = directory / "Generated.json"
        write_json(manifest, batch)
        contexts = write_json(
            directory / "watch.json",
            {
                "format": "UMF.ModHostContextSet",
                "schemaVersion": 0,
                "project": project,
                "engineDirectory": str(directory),
                "generatedManifest": str(manifest),
                "contexts": {},
            },
        )
        receipt = write_json(
            directory / "Game.target",
            {
                "Project": project,
                "TargetName": "Game",
                "Platform": platform,
                "Configuration": "Development",
                "Architecture": arch,
                "Version": {"BuildId": "1"},
                "BuildProducts": [
                    {"Path": "$(ProjectDir)/Game.modules", "Type": "RequiredResource"},
                    {"Path": "$(ProjectDir)/" + image.name, "Type": "DynamicLibrary"},
                ],
            },
        )
        command = [args.modtool, "build", "finalize-target", "--contexts", contexts, "--target-receipt", receipt]
        if (platform, arch) in {("Win64", "arm64"), ("LinuxArm64", "arm64")}:
            rejected = subprocess.run(command, capture_output=True, text=True)
            assert rejected.returncode == 1 and "receipt does not match" in rejected.stderr, rejected.stderr
            continue
        result = json.loads(run(command, capture_output=True).stdout)
        assert result["binaries"][0]["linkWitness"] == prefix + generation
        batch["generationId"] = stale
        write_json(manifest, batch)
        assert subprocess.run(command, capture_output=True).returncode != 0
        print(f"{platform}/{arch}: current host binding verified, stale symbol rejected")


def write_build_bundle(project, platform, arch):
    root = Path(project).parent
    if platform in {"LinuxArm64", "Android"}:
        producer_platform = "Linux"
    elif platform in {"IOS", "TVOS", "VisionOS"}:
        producer_platform = "Mac"
    else:
        producer_platform = platform
    producer_arch = (arch if platform == "Mac" else "arm64") if producer_platform == "Mac" else "x64"
    producer = {**variant("GameEditor", producer_arch), "platform": producer_platform}
    consumers = [producer, *game_consumers("Game", producer_platform, producer_arch)]
    sources = {"Project/Game.uproject": digest(Path(project).read_bytes())}
    for folder in ("Config", "Source", "Plugins", "Platforms"):
        for path in (root / folder).rglob("*"):
            if (
                path.suffix.lower()
                in {".ini", ".json", ".uplugin", ".cs", ".csproj", ".h", ".hpp", ".inl", ".c", ".cpp", ".cc", ".mm"}
                and path.is_file()
            ):
                content = path.read_bytes().removeprefix(b"\xef\xbb\xbf").replace(b"\r\n", b"\n")
                sources["Project/" + path.relative_to(root).as_posix()] = digest(content)
    bundle = root / "Metadata"
    bundle.mkdir()
    payloads = {
        "options.json": {
            "Project": "Project/Game.uproject",
            "SchemaVersion": 0,
            "Options": {},
            "FunctionRedirects": [],
        },
        "blueprints.json": {"format": "UMF.BlueprintExports", "schemaVersion": 0, "inputs": [], "types": []},
        "inputs.json": {
            "sources": sources,
            "assets": {},
            "assetInventory": {},
            "targetTypes": {"Game": "Game", "GameEditor": "Editor"},
            "configRoots": [],
            "config": {},
        },
    }
    hashes = {}
    for name, payload in payloads.items():
        bytes_ = encoded(payload)
        (bundle / name).write_bytes(bytes_)
        hashes[name] = digest(bytes_)
    write_json(
        bundle / "manifest.json",
        {
            "format": "UMF.MetadataBundle",
            "schemaVersion": 0,
            "generatorVersion": metadata_generator_version(),
            "project": "Project/Game.uproject",
            "sourceCommit": SOURCE_COMMIT,
            "engine": {"major": 5, "minor": 6, "patch": 1, "upstreamCommit": ENGINE_COMMIT},
            "producer": producer,
            "consumers": consumers,
            "payloads": hashes,
        },
    )
    return ["--source-commit", SOURCE_COMMIT, "--engine-commit", ENGINE_COMMIT, "--metadata-bundle", bundle]


DESKTOP_TARGETS = {("Win64", "x64"), ("Linux", "x64"), ("Mac", "x64"), ("Mac", "arm64")}
DEVICE_TARGETS = {("IOS", "arm64"), ("Android", "arm64")}


def write_build_receipt(project, generated, platform, arch, clang, triple, short_root):
    if (platform, arch) not in DESKTOP_TARGETS | DEVICE_TARGETS:
        return
    root = Path(project).parent
    batch_file = generated / "Game.generated-artifacts.json"
    generation = json.loads(batch_file.read_bytes())["generationId"]
    source = short_root / f"binding-{platform}-{arch}.c"
    image = source.with_suffix({"Win64": ".dll", "Mac": ".dylib"}.get(platform, ".so"))
    source.write_text(
        '#ifdef _WIN32\n#define API __declspec(dllexport)\n#else\n#define API __attribute__((visibility("default")))\n#endif\n'
        f"API int UMF_HostBinding_Game_{generation}(void) {{ return 1; }}\n"
    )
    binaries = root / "Binaries" / platform
    binaries.mkdir(parents=True, exist_ok=True)
    variants = root / "Intermediate/ModTools/ModHeaderTool/HostTargets/Game" / platform / "Development" / arch
    variants.mkdir(parents=True, exist_ok=True)
    if (platform, arch) in DEVICE_TARGETS:
        # Build a monolithic device product with a real exported generation witness.
        if platform == "Android":
            image = short_root / "Game-arm64.so"
            note = short_root / "android-note.S"
            note.write_text(
                '.section .note.android.ident,"a",%note\n.balign 4\n.long 8, 4, 1\n.asciz "Android"\n.long 26\n',
                encoding="ascii",
            )
            flags = ["-shared", "-fPIC", note]
            kind = "DynamicLibrary"
        else:
            image = short_root / "Game"
            flags = ["-Wl,-platform_version,ios,16.0,16.0", f"-Wl,-e,_UMF_HostBinding_Game_{generation}"]
            kind = "Executable"
        run([clang, "-target", triple, "-fuse-ld=lld", "-nostdlib", *flags, source, "-o", image])
        shutil.copy2(image, binaries / image.name)
        product = f"$(ProjectDir)/Binaries/{platform}/{image.name}"
        write_json(
            variants / "Target.json",
            {
                "target": variant("Game", arch, platform) | {"type": "Game", "linkType": "Monolithic"},
                "game": {"projectName": "Game"},
            },
        )
        write_json(
            binaries / "Game.target",
            {
                "Project": project,
                "TargetName": "Game",
                "TargetType": "Game",
                "Platform": platform,
                "Configuration": "Development",
                "Architecture": arch,
                "Launch": product,
                "Version": {"BuildId": "1"},
                "BuildProducts": [{"Path": product, "Type": kind}],
            },
        )
    else:
        flags = {"Win64": ["-Wl,/noentry"], "Mac": ["-Wl,-platform_version,macos,13.0,13.0"]}.get(platform, ["-fPIC"])
        run([clang, "-target", triple, "-fuse-ld=lld", "-shared", "-nostdlib", *flags, source, "-o", image])
        shutil.copy2(image, binaries / image.name)
        write_json(binaries / "Game.modules", {"BuildId": "1", "Modules": {"Game": image.name}})
        write_json(
            binaries / "Game.target",
            {
                "Project": project,
                "TargetName": "Game",
                "Platform": platform,
                "Configuration": "Development",
                "Architecture": arch,
                "Version": {"BuildId": "1"},
                "BuildProducts": [
                    {"Path": f"$(ProjectDir)/Binaries/{platform}/Game.modules", "Type": "RequiredResource"},
                    {"Path": f"$(ProjectDir)/Binaries/{platform}/{image.name}", "Type": "DynamicLibrary"},
                ],
            },
        )
    write_json(
        variants / "watch.json",
        {
            "format": "UMF.ModHostContextSet",
            "schemaVersion": 0,
            "project": str(project),
            "engineDirectory": str(root),
            "contexts": {},
            "generatedManifest": str(batch_file),
        },
    )


def verify_long_project_path(root, args):
    prefix = "\\\\?\\" if os.name == "nt" else ""
    with tempfile.TemporaryDirectory(dir=prefix + str(root)) as directory:
        component = "long-project-directory-" * 5
        project_root = Path(directory) / component / component / component
        project = project_root / "Game.uproject"
        project_arg = str(project).removeprefix(prefix)
        assert len(project_arg) > 260
        config = project_root / "Config"
        config.mkdir(parents=True)
        write_json(project, {"FileVersion": 3})
        write_json(project_root / "CompileActions.json", {"Actions": []})

        variant = Path("Game/Win64/Development/x64")
        mod_tools = project_root / "Intermediate/ModTools"
        generated = mod_tools / "ModHeaderTool/Generated" / variant
        generated.mkdir(parents=True)
        write_json(
            generated / "Game.generated-artifacts.json",
            {
                "format": "UMF.GeneratedArtifacts",
                "purpose": "Host",
                "status": "Complete",
                "target": "Game",
                "platform": "Win64",
                "configuration": "Development",
                "architecture": "x64",
                "generatedFiles": [],
                "schemaVersion": 0,
                "unresolvedTypeCount": 0,
                "generationId": "a" * 64,
                "contractHash": "a" * 64,
                "projectionHash": "a" * 64,
                "nativeABIHash": "a" * 64,
                "compilationUnits": [{"ownerModule": "Game", "role": "HostBinding"}],
            },
        )
        write_build_receipt(str(project), generated, "Win64", "x64", args.clang, "x86_64-pc-windows-msvc", root)
        bundle = write_build_bundle(project, "Win64", "x64")
        run(
            [
                args.modtool,
                "build",
                "build-target-from-metadata",
                "--engine",
                args.engine,
                "--project",
                project_arg,
                "--target",
                "Game",
                "--platform",
                "Win64",
                "--configuration",
                "Development",
                "--architecture",
                "x64",
                "--build-mode",
                "normal",
                *bundle,
            ],
            env={**os.environ, "PYTHONHOME": sys.base_prefix},
        )
        work = mod_tools / "HookBuild" / variant
        assert json.loads((work / "objects.json").read_text(encoding="utf-8")) == {}
        assert not list(work.glob(".mbt-stage-*"))


def verify_hook_marker(header, source, flags, args, project, options, request):
    declaration = header.read_text(encoding="utf-8")
    scan = scan_command(args.modtool, project, options)
    generate = generate_command(args.modtool, request)
    try:
        header.write_text(declaration.replace("MOD_EXPORT_HOOK()", "MOD_EXPORT_HOOK( /* marker */ )"), encoding="utf-8")
        report = json.loads(run(scan, capture_output=True).stdout)
        metadata = report["Exports"][0]["Metadata"]
        assert metadata["AllowedStages"] == ["Pre", "On", "Post"]
        assert metadata["AllowedOperations"] == ["ModifyInputs", "Cancel", "Replace"]
        compile_cpp = [args.clang, *flags, "-DMOD_API_BOOTSTRAP=1", "-fsyntax-only", source]
        for field, error in (
            (",", "expected a field name"),
            ("HostEndpoint=Hook", "unknown field 'HostEndpoint'"),
            ('ExportVersion="1.0"', "unknown field 'ExportVersion'"),
            ('CompatibleNames=("OldHealth"), Permission="Other"', "unknown field 'Permission'"),
            ("AllowedStages=(Post)", "unknown field 'AllowedStages'"),
            ("NoPre, NoPre", "duplicate field 'NoPre'"),
            ("NoOn=false", "'NoOn' is a bare flag"),
            ("NoPost=true", "'NoPost' is a bare flag"),
            ("NoPrefix", "unknown field 'NoPrefix'"),
            ("NoOn,", "expected a field name"),
            ("NoPost,, NoPre", "expected a field name"),
        ):
            invalid = declaration.replace("MOD_EXPORT_HOOK()", f"MOD_EXPORT_HOOK({field})")
            header.write_text(invalid, encoding="utf-8")
            rejected = subprocess.run(scan, capture_output=True, text=True)
            assert rejected.returncode and error in rejected.stderr, rejected.stderr
            rejected = subprocess.run(compile_cpp, capture_output=True, text=True)
            assert rejected.returncode and "MOD_EXPORT_HOOK" in rejected.stderr, rejected.stderr
        # Even a third-party header that still swallows arguments must fail MHT generation.
        header.write_text(
            declaration.replace('#include "ModExportMacros.h"', "#define MOD_EXPORT_HOOK(...)").replace(
                "MOD_EXPORT_HOOK()", "MOD_EXPORT_HOOK(AllowedStages=(Post))"
            ),
            encoding="utf-8",
        )
        rejected = subprocess.run(generate, capture_output=True, text=True)
        assert rejected.returncode and "unknown field 'AllowedStages'" in rejected.stderr, rejected.stderr
        for names, error in (
            ('"OldHealth", "OldHealth"', "duplicate 'CompatibleNames' entry"),
            ("OldHealth", "expects a quoted function identifier"),
            ('"Bad-Name"', "expects a quoted function identifier"),
            ('"changeHealth"', "duplicate or inconsistent extension ID"),
            ('"Old_Health", "OldHealth"', "duplicate or inconsistent extension ID"),
        ):
            header.write_text(
                declaration.replace("MOD_EXPORT_HOOK()", f"MOD_EXPORT_HOOK(CompatibleNames = ({names}))"),
                encoding="utf-8",
            )
            rejected = subprocess.run(generate, capture_output=True, text=True)
            assert rejected.returncode and error in rejected.stderr, rejected.stderr
        header.write_text(
            declaration.replace("MOD_EXPORT_HOOK()", 'MOD_EXPORT_HOOK(CompatibleNames = ("AddHealth"))').replace(
                "float Health;", "MOD_EXPORT_HOOK()\nfloat AddHealth(float Delta);\nfloat Health;"
            ),
            encoding="utf-8",
        )
        rejected = subprocess.run(generate, capture_output=True, text=True)
        assert rejected.returncode and "duplicate or inconsistent extension ID" in rejected.stderr, rejected.stderr
        header.write_text(
            declaration.replace("MOD_EXPORT_HOOK()", "MOD_EXPORT_HOOK(CompatibleNames = ())"), encoding="utf-8"
        )
        assert json.loads(run(scan, capture_output=True).stdout)["Exports"][0]["Metadata"]["CompatibleNames"] == []
        run(compile_cpp)
    finally:
        header.write_text(declaration, encoding="utf-8")


def verify_hook_stages(header, source, flags, args, project, options, request, generated):
    declaration = header.read_text(encoding="utf-8")
    implementation = source.read_text(encoding="utf-8")
    stages = ("Pre", "On", "Post")
    contract = generated / "Contract/Game.sdkcontract.json"
    host = generated / "Host/Game/Game.modhost.cpp"
    copy = generated / "Diagnostics/HookSources/Game/GameCharacter.cpp"
    generate = generate_command(args.modtool, request)
    scan = scan_command(args.modtool, project, options)
    signatures = set()
    try:
        for count in range(len(stages) + 1):
            for omitted in combinations(stages, count):
                markers = ["No" + stage for stage in omitted]
                markers.insert(1, 'CompatibleNames = ("OldHealth")')
                marker = "MOD_EXPORT_HOOK(" + ", /* stage */ ".join(markers) + ")"
                header.write_text(declaration.replace("MOD_EXPORT_HOOK()", marker), encoding="utf-8")
                report = json.loads(run(scan, capture_output=True).stdout)
                metadata = report["Exports"][0]["Metadata"]
                allowed = [stage for stage in stages if stage not in omitted]
                operations = (["ModifyInputs", "Cancel"] if "Pre" in allowed else []) + (
                    ["Replace"] if "On" in allowed else []
                )
                assert metadata["AllowedStages"] == allowed and metadata["AllowedOperations"] == operations
                assert all(metadata["No" + stage] is True for stage in omitted)
                run([args.clang, *flags, "-DMOD_API_BOOTSTRAP=1", "-fsyntax-only", source])
                run(generate, capture_output=True)
                entries = json.loads(contract.read_bytes()).get("extensions", [])
                if not allowed:
                    assert not entries and not copy.exists()
                    assert not (generated / "Diagnostics/HookSources.json").exists()
                    assert not (generated / "SDK/Public/Game.modextensionsabi.h").exists()
                    continue
                mask = (3 if "Pre" in allowed else 0) | (16 if "On" in allowed else 0)
                assert {e["id"] for e in entries} == {
                    "hook/ue.game.gamecharacter/change-health",
                    "hook/ue.game.gamecharacter/old-health",
                }
                assert all(entry["operations"] == mask for entry in entries)
                definitions = host.read_text(encoding="utf-8-sig")
                for stage in stages:
                    enabled = stage in allowed
                    assert all(entry.get(stage.lower(), False) is enabled for entry in entries)
                    assert definitions.count(f"Entry.b{stage} = {str(enabled).lower()};") == len(entries)
                signatures.add(next(e["signatureHash"] for e in entries if e["id"].endswith("/change-health")))
                assert copy.read_text(encoding="utf-8-sig").count("AGameCharacter_ChangeHealth::Dispatch") == 1
        assert len(signatures) == 7
        # A second Hook in the same translation unit still needs a copy when ChangeHealth is fully disabled.
        header.write_text(
            header.read_text(encoding="utf-8").replace(
                "float Health;", "MOD_EXPORT_HOOK(NoPre)\nfloat Heal(float Delta);\nfloat Health;"
            ),
            encoding="utf-8",
        )
        source.write_text(
            implementation + "\nfloat AGameCharacter::Heal(float Delta) { return Health += Delta; }\n",
            encoding="utf-8",
        )
        run(generate, capture_output=True)
        assert [e["id"] for e in json.loads(contract.read_bytes())["extensions"]] == ["hook/ue.game.gamecharacter/heal"]
        rewritten = copy.read_text(encoding="utf-8-sig")
        assert "AGameCharacter_Heal::Dispatch" in rewritten
        assert "AGameCharacter_ChangeHealth::Dispatch" not in rewritten
    finally:
        header.write_text(declaration, encoding="utf-8")
        source.write_text(implementation, encoding="utf-8")


def verify_discovery_conflicts(header, source, build_input, options, request, args):
    generate = generate_command(args.modtool, request)
    files = [header, source, Path(build_input), Path(options)]
    saved = {file: file.read_bytes() for file in files}
    try:
        header.write_bytes(
            saved[header] + b"\nclass OtherOwner { public: MOD_EXPORT_HOOK() float Change(float Value); };\n"
        )
        source.write_bytes(saved[source] + b"\nfloat OtherOwner::Change(float Value) { return Value; }\n")
        build = json.loads(saved[Path(build_input)])
        build["reflection"].append(
            {
                "cpp": "OtherOwner",
                "module": "Game",
                "path": "/Script/Game.GameCharacter",
                "file": str(header),
            }
        )
        write_json(Path(build_input), build)
        collision = subprocess.run(generate, capture_output=True, text=True)
        assert collision.returncode == 1 and "type identity 'ue.game.gamecharacter' is already used" in collision.stderr

        header.write_text(
            '#pragma once\n#include "ModExportMacros.h"\nclass UObject {};\n'
            "class UScoped : public UObject { public: static void StaticClass();\n"
            "MOD_EXPORT_API(Scope=World, Thread=GameThread) bool A();\n"
            "MOD_EXPORT_API(Scope=Player, Thread=GameThread) bool B(); };\n",
            encoding="utf-8",
        )
        source.write_text(
            '#include "GameCharacter.h"\nbool UScoped::A() { return true; }\nbool UScoped::B() { return true; }\n',
            encoding="utf-8",
        )
        metadata = json.loads(saved[Path(options)])
        metadata["Options"].update(APIScopes=["World", "Player"], APIThreads=["GameThread"])
        write_json(Path(options), metadata)
        Path(build_input).write_bytes(saved[Path(build_input)])
        scope = subprocess.run(generate, capture_output=True, text=True)
        assert scope.returncode != 0 and "conflicting export scopes" in scope.stderr, scope.stderr
    finally:
        for file, data in saved.items():
            file.write_bytes(data)


def verify(root, args, platform, arch, triple, apple_platform=None):
    module = root / "Source/Game"
    module.mkdir(parents=True)
    (module / "Game.Build.cs").touch()
    project = write_json(root / "Game.uproject", {})
    source = module / "GameCharacter.cpp"
    header = module / "GameCharacter.h"
    header.write_text(
        '#pragma once\n#include "ModExportMacros.h"\nclass AGameCharacter {\npublic:\n'
        "MOD_EXPORT_HOOK()\nfloat ChangeHealth(float Delta);\nfloat Health;\n};\n",
        encoding="utf-8",
    )
    source.write_text(
        '#include "GameCharacter.h"\nfloat AGameCharacter::ChangeHealth(float Delta) { return Health += Delta; }\n',
        encoding="utf-8",
    )
    options = write_hook_options(root, project)
    flags = [
        f"--target={triple}",
        "-I" + EXPORT_HEADERS.as_posix(),
        "-std=c++20",
        "-ffreestanding",
        "-fno-exceptions",
        "-fno-rtti",
        "-DUE_TARGET_NAME=Game",
        '-DUE_MODULE_NAME="Game"',
        "-DUE_BUILD_DEVELOPMENT=1",
        f"-DUBT_COMPILED_PLATFORM={platform}",
    ]
    obj = root / ("character.obj" if platform == "Win64" else "character.o")
    analysis_flags = []
    if platform == "Linux":
        analysis_flags = [
            "-MD",
            f"-MF{obj.with_suffix('.d')}",
            "-gz=zlib",
            "-Werror=unused-command-line-argument",
        ]
    database = write_json(
        root / "compile_commands.json",
        [
            {
                "directory": str(root),
                "file": str(source),
                "arguments": [str(args.clang), *flags, *analysis_flags, "-c", str(source), "-o", str(obj)],
            }
        ],
    )
    analysis_arguments = ["-resource-dir=" + str(args.resource_dir)]
    if platform == "Mac":
        analysis_arguments.append("-UTARGET_OS_UEFI")
    build_input = write_json(
        root / "BuildInput.json",
        {
            "schemaVersion": 0,
            "objectReturnPolicy": "ErrorIfNull",
            "project": project,
            "target": "Game",
            "platform": platform,
            "configuration": "Development",
            "architecture": arch,
            "compilationDatabase": database,
            "analysisArguments": analysis_arguments,
            "reflection": [
                {
                    "cpp": "AGameCharacter",
                    "module": "Game",
                    "path": "/Script/Game.GameCharacter",
                    "file": str(header),
                }
            ],
            "modules": [{"name": "Game", "sourceDirectory": str(module), "translationUnits": [str(source)]}],
        },
    )
    generated = root / "Intermediate/ModTools/ModHeaderTool/Generated/Game" / platform / "Development" / arch
    (root / "Config").mkdir()
    request = write_json(
        root / "Generation.json",
        {
            "format": "UMF.ModHeaderGenerationRequest",
            "schemaVersion": 0,
            "purpose": "Host",
            "buildInput": build_input,
            "outputDirectory": str(generated),
            "libclang": str(args.libclang),
            "metadataOptions": options,
            "lifecycleSource": str(MOD_HOST / "ModEnv/Public"),
            "authoring": AUTHORING,
        },
    )
    generate = generate_command(args.modtool, request)
    contract_file = generated / "Contract/Game.sdkcontract.json"
    declaration = header.read_text(encoding="utf-8")
    original_contract = None
    if (platform, arch) in {("Win64", "x64"), ("LinuxArm64", "arm64"), ("Mac", "arm64")}:
        reflected = json.loads(Path(build_input).read_bytes())
        write_json(Path(build_input), {**reflected, "reflection": []})
        run(generate)
        (native,) = json.loads(contract_file.read_bytes())["extensions"]
        assert native["id"] == "hook/cpp.game.agamecharacter/change-health", native
        write_json(Path(build_input), reflected)
        run(generate)
        (automatic,) = json.loads(contract_file.read_bytes())["extensions"]
        assert automatic["id"] == "hook/ue.game.gamecharacter/change-health", automatic
    if (platform, arch) == ("Win64", "x64"):
        verify_discovery_conflicts(header, source, build_input, options, request, args)
        verify_hook_marker(header, source, flags, args, project, options, request)
        verify_hook_stages(header, source, flags, args, project, options, request, generated)
        header.write_text(declaration.replace("MOD_EXPORT_HOOK()", "MOD_EXPORT_HOOK(NoOn)"), encoding="utf-8")
        settings = Path(project).parent / "Config/DefaultGameMod.ini"
        settings.parent.mkdir(exist_ok=True)
        settings.write_text("[ModSDK]\nNativeNamespace=PublishedNative\n", encoding="utf-8")
        run(generate)
        sdk = json.loads(contract_file.read_bytes())
        assert sdk["connectionDescriptor"] == "Contract/PublishedNative.clientabi.json", sdk
        assert sdk["modLifecycle"]["module"] == "ModEnv", sdk
        assert sdk["sdkCallVersion"] == sdk["catalog"]["version"] == 1, sdk
        assert sdk["catalog"]["channels"] == sdk["extensions"], sdk
        assert sdk["wasm"]["version"] == 1 and sdk["wasm"]["module"] == "umf.v1", sdk
        assert (generated / "Client/PublishedNativeModClient/PublishedNativeModClient.modclient.cpp").is_file()
        settings.unlink()
        run(generate)
        (original_contract,) = json.loads(contract_file.read_bytes())["extensions"]
    header.write_text(
        declaration.replace("ChangeHealth", "AdjustHealth").replace(
            "MOD_EXPORT_HOOK()", 'MOD_EXPORT_HOOK(NoOn, CompatibleNames = ("ChangeHealth", "UpdateHealth"))'
        ),
        encoding="utf-8",
    )
    source.write_text(source.read_text().replace("ChangeHealth", "AdjustHealth"), encoding="utf-8")
    run(generate)
    contracts = {entry["id"]: entry for entry in json.loads(contract_file.read_bytes())["extensions"]}
    prefix = "hook/ue.game.gamecharacter/"
    assert set(contracts) == {prefix + name for name in ("change-health", "adjust-health", "update-health")}
    assert all(not entry.get("on", False) and entry["operations"] == 3 for entry in contracts.values())
    if original_contract is not None:
        assert contracts[original_contract["id"]] == original_contract
    native = (generated / "SDK/Public/Game.modextensionsabi.h").read_text(encoding="utf-8-sig")
    for hook_id, contract in contracts.items():
        symbol = "UMF_Ext_" + hook_id.replace("/", "_").replace(".", "_").replace("-", "_")
        assert f'#define {symbol}_ID "{hook_id}"' in native
        assert f'#define {symbol}_SIGNATURE "{contract["signatureHash"]}"' in native
    if (platform, arch) in (("Linux", "x64"), ("IOS", "iossimulator")):
        input_path = Path(build_input)
        mismatch = json.loads(input_path.read_text())
        mismatch["architecture"] = "arm64"
        write_json(input_path, mismatch)
        rejected = subprocess.run(generate, capture_output=True, text=True)
        assert rejected.returncode and "does not match compiler triple" in rejected.stderr
        mismatch["architecture"] = arch
        write_json(input_path, mismatch)
    source_map = generated / "Diagnostics/HookSources.json"
    (unit,) = json.loads(source_map.read_bytes())["units"]
    assert Path(unit["source"]) == source
    witness = unit["witness"]
    if platform == "Mac":
        verify_source = (generated / "Host/Game/Game.modverify.cpp").read_text(encoding="utf-8-sig")
        verify_macros = verify_source.splitlines()
        assert "#ifdef TARGET_OS_UEFI" not in verify_macros
        assert "#ifdef UE_BUILD_DEVELOPMENT" in verify_macros
    host = (generated / "Host/Game/Game.modhost.cpp").read_text(encoding="utf-8-sig")
    assert f'extern "C" UMF_HOOK_LOCAL void {witness}();' in host and f"    {witness}();" in host
    assert host.count('Entry.DispatchId = FName(TEXT("' + prefix + 'adjust-health"));') == 2
    helpers = (generated / "Host/Game/Game.modextensions.h").read_text(encoding="utf-8-sig")
    assert helpers.count("static FValue Dispatch(") == 1 and "struct AGameCharacter_AdjustHealth" in helpers

    # Stand-ins for engine types let the actual MHT-generated header compile without an SDK/sysroot.
    for name in ("CoreGlobals.h", "Logging/LogMacros.h", "Math/UnrealMathUtility.h"):
        path = root / name
        path.parent.mkdir(exist_ok=True)
        path.write_text("", encoding="utf-8")
    (root / "ModExtensionSubsystem.h").write_text(
        r"""#pragma once
#define TEXT(x) x
#define UE_LOG(...) ((void)0)
using TCHAR = char;
struct FName { FName(const char*) {} };
struct FMath { static bool IsFinite(float x) { return __builtin_isfinite(x); } };
template<class> struct TFunctionRef;
template<class R, class A> struct TFunctionRef<R(A)> {
    template<class F> TFunctionRef(const F& f) : ctx(&f), call([](const void* c, A a) { return (*static_cast<const F*>(c))(a); }) {}
    R operator()(A a) const { return call(ctx, a); }
    const void* ctx; R (*call)(const void*, A);
};
namespace Mod::API { enum class EError { None }; }
namespace Mod::Extension {
struct FEndpoint {};
template<class T> struct THandlerCalls {};
template<class T> struct TCoreResult { T Value; Mod::API::EError Error; bool bCommitted; };
template<class T> using THookResult = TCoreResult<T>;
}
struct UModExtensionSubsystem {
    template<class T, class S, class C, class V, class R>
    static auto InvokeScalar(S&, FName, Mod::Extension::FEndpoint&, T v, C core, V, R) { return core(v); }
};
""",
        encoding="utf-8",
    )
    args_to_compile = [
        *flags,
        "-O1",
        "-I" + module.as_posix(),
        "-I" + root.as_posix(),
        "-I" + (generated / "Host/Game").as_posix(),
        "-c",
        source.as_posix(),
        "-o",
        obj.as_posix(),
    ]
    rsp = root / "compile options.rsp"
    rsp.write_text("\n".join('"' + token.replace('"', '\\"') + '"' for token in args_to_compile), encoding="utf-8")
    nested = root / "nested.rsp"
    nested.write_text('@"' + rsp.as_posix() + '"', encoding="utf-8")
    action = {
        "Id": 0,
        "Type": "Compile",
        "CommandPath": str(args.clang),
        "WorkingDirectory": str(root),
        "CommandArguments": '@"' + nested.as_posix() + '"',
        "ProducedItems": [str(obj)],
        "PrerequisiteActions": [],
        "CommandVersion": "test",
    }
    if os.name == "nt" and platform == "Win64" and arch == "x64":
        action["CommandPath"] = str(root / "cl-filter.exe")
        action["CommandArguments"] = f'-dependencies=fixture.txt -- "{args.clang}" ' + action["CommandArguments"]
    graph = root / "CompileActions.json"
    # An up-to-date target receipt can leave no WriteMetadata action between the links and the post-build script.
    write_json(
        graph,
        {
            "Actions": [
                action,
                {
                    "Id": 1,
                    "Type": "PostBuildStep",
                    "PrerequisiteActions": [],
                    "ProducedItems": [str(root / "post.ran")],
                },
                {"Id": 2, "Type": "Link", "PrerequisiteActions": [0], "ProducedItems": [str(root / "game.linked")]},
                {"Id": 3, "Type": "Link", "PrerequisiteActions": [0], "ProducedItems": [str(root / "module.linked")]},
            ]
        },
    )
    write_build_receipt(project, generated, platform, arch, args.clang, triple, root)
    bundle = write_build_bundle(project, platform, arch)
    build = [
        args.modtool,
        "build",
        "build-target-from-metadata",
        "--engine",
        args.engine,
        "--project",
        project,
        "--target",
        "Game",
        "--platform",
        platform,
        "--configuration",
        "Development",
        "--architecture",
        arch,
        "--build-mode",
        "normal",
        *bundle,
    ]
    env = {**os.environ, "PYTHONHOME": sys.base_prefix}
    if (platform, arch) in DESKTOP_TARGETS | DEVICE_TARGETS:
        run(build, env=env)
    else:
        rejected = subprocess.run(build, env=env, capture_output=True, text=True)
        assert rejected.returncode == 1 and "does not cover" in rejected.stderr, rejected.stderr
        # These triples still exercise instrumentation and the negative stale-link check below.
        staged_source = generated / unit["generated"]
        inputs = [staged_source if token == source.as_posix() else token for token in args_to_compile]
        run([args.clang, *inputs])
    if platform == "Linux":
        write_json(graph, {"Actions": []})
        run(build, env=env)
        saved = source_map.read_bytes()
        source_map.write_bytes(saved + b" ")
        try:
            rejected = subprocess.run(build, env=env, capture_output=True, text=True)
            assert rejected.returncode and "Hook source map changed after generation" in rejected.stderr
        finally:
            source_map.write_bytes(saved)
    probe = root / "check.cpp"
    probe.write_text(
        '#if defined(_WIN32)\nextern "C" int _fltused = 0;\n#define LOCAL\n#else\n'
        '#define LOCAL __attribute__((visibility("hidden")))\n#endif\n'
        f'extern "C" LOCAL void {witness}();\n'
        "#if defined(_M_ARM64EC) || defined(__arm64ec__)\n"
        # A data relocation checks the same witness without requiring an x64 interop call in this SDK-only probe.
        f'extern "C" void (*check)() = &{witness};\n'
        "#else\n"
        f'extern "C" void check() {{ {witness}(); }}\n#endif\n',
        encoding="utf-8",
    )
    probe_obj = root / "check.o"
    run([args.clang, *flags, "-c", probe, "-o", probe_obj])

    def tool(name):
        return args.clang.with_name(name + args.clang.suffix)

    if platform == "Win64":
        link = [
            tool("lld-link"),
            "/dll",
            "/noentry",
            "/nodefaultlib",
            "/machine:" + arch,
            "/export:check",
            "/out:" + str(root / "game.dll"),
        ]
        if arch == "arm64ec":
            link.append(args.arm64ec_runtime)
    elif apple_platform:
        os_name, version = apple_platform
        link = [
            tool("ld64.lld"),
            "-dylib",
            "-arch",
            "x86_64" if arch == "x64" else "arm64",
            "-platform_version",
            os_name,
            version,
            version,
            "-o",
            root / "game.dylib",
        ]
    else:
        link = [tool("ld.lld"), "-shared", "-o", root / "game.so"]
    run([*link, obj, probe_obj])
    original_obj = obj.with_stem("original-character")
    run([args.clang, *flags, "-c", source, "-o", original_obj])
    failed = subprocess.run([*link, original_obj, probe_obj], capture_output=True, text=True)
    assert failed.returncode and witness in failed.stderr + failed.stdout, failed.stderr + failed.stdout
    if apple_platform:
        # UE allows dynamic lookup in cross-referenced Mac modules. Run the same post-link check as UBT.
        relaxed = [*link, "-undefined", "dynamic_lookup"]
        receipt = root / "Game.target"
        write_json(receipt, {"BuildProducts": [{"Type": "DynamicLibrary", "Path": "$(ProjectDir)/game.dylib"}]})
        nm = [str(tool("llvm-nm"))]
        original = subprocess.run([*relaxed, original_obj, probe_obj], capture_output=True, text=True)
        if original.returncode:
            assert witness in original.stderr
        else:
            try:
                verify_target(root, receipt, generated, nm)
            except ValueError as error:
                assert witness in str(error)
            else:
                raise AssertionError("An original object passed the Mach-O post-link check")
        run([*relaxed, obj, probe_obj])
        verify_target(root, receipt, generated, nm)
    print(f"{platform}/{arch}: generated object linked; original rejected", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("clang", "resource-dir", "modtool", "libclang"):
        parser.add_argument("--" + field, type=lambda p: Path(p).resolve(strict=True), required=True)
    parser.add_argument(
        "--arm64ec-runtime",
        type=lambda p: Path(p).resolve(strict=True),
        help="also check Windows ARM64EC using the Windows SDK um/arm64/arm64rt.lib",
    )
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="umf hook targets ") as directory:
        root = Path(directory)

        def with_ubt(function, *arguments):
            if not hasattr(args, "engine"):
                args.engine = prepare_fake_ubt(root)
            return function(*arguments)

        cases = [
            ("In-process Hooks across translation units", verify_in_process_hooks, root / "unified-hooks", args),
            ("Linked plugin in the isolated project", verify_isolated_plugin_mount, root / "isolated-plugin", args),
            ("Source watch", verify_source_watch, root / "source-watch", args.modtool),
            ("Empty host finalization", verify_empty_host_finalization, root / "empty", args.modtool),
            ("Direct host finalization", verify_direct_host_finalization, root / "host", args),
            ("Long project path", with_ubt, verify_long_project_path, root, args),
        ]
        for target in (
            ("Win64", "x64", "x86_64-pc-windows-msvc"),
            ("Win64", "arm64", "aarch64-pc-windows-msvc"),
            ("Linux", "x64", "x86_64-unknown-linux-gnu"),
            ("LinuxArm64", "arm64", "aarch64-unknown-linux-gnu"),
            ("Mac", "x64", "x86_64-apple-macos13", ("macos", "13.0")),
            ("Mac", "arm64", "arm64-apple-macos13", ("macos", "13.0")),
            ("IOS", "arm64", "arm64-apple-ios16", ("ios", "16.0")),
            ("IOS", "iossimulator", "arm64-apple-ios16-simulator", ("ios-simulator", "16.0")),
            ("TVOS", "arm64", "arm64-apple-tvos16", ("tvos", "16.0")),
            ("TVOS", "tvossimulator", "arm64-apple-tvos16-simulator", ("tvos-simulator", "16.0")),
            ("VisionOS", "arm64", "arm64-apple-xros1", ("xros", "1.0")),
            ("VisionOS", "iossimulator", "arm64-apple-xros1-simulator", ("12", "1.0")),
            ("Android", "arm64", "aarch64-linux-android26"),
            ("Android", "x64", "x86_64-linux-android26"),
        ):
            cases.append((f"{target[0]} {target[1]}", with_ubt, verify, root / target[0] / target[1], args, *target))
        if args.arm64ec_runtime:
            cases.append(
                (
                    "Win64 arm64ec",
                    with_ubt,
                    verify,
                    root / "Win64/arm64ec",
                    args,
                    "Win64",
                    "arm64ec",
                    "arm64ec-pc-windows-msvc",
                )
            )
        run_cases(cases)
