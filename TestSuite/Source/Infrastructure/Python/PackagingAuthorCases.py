# Copyright (c) 2026 Nelaric Contributors
"""Exercise the SDK generator and the Mod editor's packaging commandlet."""

import json
import os
import shutil
import struct
from pathlib import Path

from .Automation import editor_command, headless_editor_args
from .PackagingArchive import digest, encode
from .TestContext import TestContext, cancel_test, expect_equal, output_of, read_json, require, run

PROJECT = "AuthorProbe"
EDITOR_ONLY_DIAGNOSTIC = "Game targets are not currently supported from this engine distribution."


def build_editor_fixture(context):
    """Compile the actual packager for CI's Editor distribution without Game support."""
    root = context.run_dir / "AuthorFixture"
    sdk = root / "Plugins/AuthorFixtureSDK"
    sdk.mkdir(parents=True)
    runtime = context.plugin
    resources = runtime / "Tools/ModSDKTool/Resources/DevelopmentEditor"
    stage = root / "Stage.cmake"
    stage.write_text(
        """include("${resources}/Files.cmake")
foreach(resource IN LISTS development_editor_files)
    if(resource MATCHES "^Source/DevelopmentEditor/")
        development_editor_source_path("${resource}" source)
        get_filename_component(directory "${sdk}/${resource}" DIRECTORY)
        file(MAKE_DIRECTORY "${directory}")
        file(COPY_FILE "${source}" "${sdk}/${resource}")
    endif()
endforeach()
""",
        encoding="utf-8",
    )
    output_of(
        run(["cmake", f"-Dresources={resources}", f"-Dsdk={sdk}", "-P", stage], cwd=root), "Stage packager sources"
    )

    # The editor distribution cannot build a game. Use the same Wasm adapter and
    # reflected ModEnv service declarations as the generated author SDK.
    modules = sdk / "Source"
    packaging = modules / "DevelopmentEditor/Private/Packaging"
    mod_host = runtime / "Source/Runtime/ModHost"
    shutil.copytree(mod_host / "ModWASM/Authoring", packaging / "Adapters/Wasm")
    (packaging / "ModAuthoringRegistry.inl").write_text(
        """#include "Adapters/Wasm/Adapter.h"
namespace Mod::Editor
{
void FModAuthoring::Load()
{
    Register(TEXT("Wasm"), TEXT("Resources/Authoring/Wasm"), MakeUnique<FWasmAuthoring>());
}
}
""",
        encoding="utf-8",
    )
    env_module = modules / "ModEnv"
    (env_module / "Public").mkdir(parents=True)
    (env_module / "Private").mkdir()
    shutil.copy2(mod_host / "ModEnv/Public/ModServiceLibrary.h", env_module / "Public")
    (env_module / "ModEnv.Build.cs").write_text(
        """using UnrealBuildTool;
public class ModEnv : ModuleRules
{
    public ModEnv(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
    }
}
""",
        encoding="utf-8",
    )
    generator = (runtime / "Tools/Source/SDK/Generation/SDKPluginGenerator.cpp").read_text(encoding="utf-8-sig")
    service_source = next(
        block.split(')UMF";', 1)[0]
        for block in generator.split('R"UMF(')[1:]
        if block.lstrip().startswith('#include "ModServiceLibrary.h"')
    )
    (env_module / "Private/ModServiceLibrary.cpp").write_text(
        service_source + '\n#include "Modules/ModuleManager.h"\nIMPLEMENT_MODULE(FDefaultModuleImpl, ModEnv);\n',
        encoding="utf-8",
    )
    rules = modules / "DevelopmentEditor/DevelopmentEditor.Build.cs"
    rules.write_text(
        rules.read_text(encoding="utf-8-sig").replace('"CoreUObject",', '"CoreUObject", "ModEnv",'),
        encoding="utf-8",
    )

    operation = "hook/ue.common.modtestactor/change-value"
    signature = digest(operation.encode("ascii"))
    prefix = "umf_create_"
    settings = json.dumps(
        {
            "sdkVersion": "1.0.0",
            "sdkCallVersion": 1,
            "catalog": {
                "version": 1,
                "types": [],
                "operations": [],
                "services": [],
                "channels": [
                    {"id": operation, "kind": "Hook", "signatureHash": signature, "inputType": "int32", "post": True}
                ],
            },
            "gameProject": {"projectName": "TestSuite"},
            "extensions": [{"id": operation, "signatureHash": signature}],
            "types": [],
            "wasm": {
                "version": 1,
                "target": "wasm32",
                "module": "umf.v1",
                "factoryPrefix": prefix,
                "imports": ["invoke", "next"],
                "exports": [
                    {"name": "umf_" + name}
                    for name in ("init", "buffer", "describe", "dispatch", "destroy", "shutdown")
                ],
            },
        }
    )
    # No generated Blueprint parents exist in this C++-only fixture.
    blueprint = sdk / "Source/DevelopmentEditor/Private/GameExportBlueprintSDK.h"
    blueprint.write_text(
        """#pragma once
namespace Mod::SDK
{
inline bool IsBlueprintParent(const UClass*) { return false; }
template<class F> bool DescribeBlueprintClass(const UClass*, FString&, FString&, F&&) { return false; }
}
""",
        encoding="utf-8",
    )
    header = sdk / "Source/DevelopmentEditor/Private/Packaging/ModSdkPackageData.h"
    header.write_text(
        "#pragma once\n#define UMF_AUTHOR_RELEASE 1\n"
        f"namespace Mod::Editor {{ inline constexpr const char* AuthorSettings[] = {{{json.dumps(settings)}}}; }}\n",
        encoding="utf-8",
    )
    descriptor = sdk / f"{sdk.name}.uplugin"
    descriptor.write_bytes(
        encode(
            {
                "FileVersion": 3,
                "Version": 1,
                "EnabledByDefault": True,
                "Modules": [
                    {"Name": "ModEnv", "Type": "Runtime", "LoadingPhase": "Default"},
                    {"Name": "DevelopmentEditor", "Type": "Editor", "LoadingPhase": "Default"},
                ],
            }
        )
    )
    project = root / "AuthorFixture.uproject"
    project.write_bytes(encode({"FileVersion": 3, "DisableEnginePluginsByDefault": True}))
    command = context.ubt_command(project)
    command[2] = "UnrealEditor"
    build = run([*command, f"-Plugin={descriptor}"], cwd=context.engine() / "Source")
    (context.run_dir / "AuthorFixture.log").write_text(build.stdout, encoding="utf-8")
    output_of(build, "Build the packager against the Editor-only SDK")

    includes = sdk / "Native/Include/SDK/Public"
    includes.mkdir(parents=True)
    (includes / "ModTestActor.h").write_text('#pragma once\n#include "GameNativeSDK.h"\n', encoding="utf-8")
    (includes / "GameNativeSDK.h").write_text('#pragma once\n#include "ModExtensionABI.h"\n', encoding="utf-8")
    shutil.copy2(mod_host / "ModEnv/Public/ModExtensionABI.h", includes)
    (includes / "ModWasmTypes.json").write_bytes(
        encode(
            {
                "factoryPrefix": prefix,
                "types": [
                    {
                        "class": "UModTestActorModBehavior",
                        "id": "/Script/Common.ModTestActor",
                        "scope": "World",
                        "callbacks": [
                            {
                                "method": "Hook_PostChangeValue",
                                "operationId": operation,
                                "signatureId": signature,
                                "stage": "Post",
                            }
                        ],
                    }
                ],
            }
        )
    )
    # Stop at compiler invocation on Editor-only machines. ModTool rejects the response-file argument.
    tools = sdk / "Resources/Toolchains/Wasm"
    suffix = ".exe" if context.platform == "Win64" else ""
    compiler = tools / f"bin/clang++{suffix}"
    compiler.parent.mkdir(parents=True)
    shutil.copy2(context.modtool(), compiler)
    for dependency in (
        f"bin/wasm-ld{suffix}",
        "lib/ModWasmAbort.o",
        "lib/clang/include/stddef.h",
        "lib/clang/libclang_rt.builtins.a",
        "share/wasi-sysroot/include/wasm32-wasip1/stdlib.h",
        "share/wasi-sysroot/lib/wasm32-wasip1/noeh/libc++.a",
        "share/wasi-sysroot/lib/wasm32-wasip1/noeh/libc++abi.a",
        "share/wasi-sysroot/lib/wasm32-wasip1/libc.a",
    ):
        path = tools / dependency
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"Compiler probe only")
    return sdk


def prepare_author_sdk(context):
    host = context.built_host()
    process = run(
        context.tool_command(
            "sdk",
            "build-author-sdk",
            "--engine",
            context.engine(),
            "--project",
            host / context.project.name,
        ),
        cwd=host,
    )
    (context.run_dir / "AuthorSDK.log").write_text(process.stdout, encoding="utf-8")
    editor_only = process.returncode != 0 and EDITOR_ONLY_DIAGNOSTIC in process.stdout
    if editor_only:
        sdk = build_editor_fixture(context)
    else:
        output_of(process, "Generate the copy-ready author SDK")
        result = read_json(host / "Intermediate/ModTools/DevelopmentSDK/AuthorResult.json")
        expect_equal(result["status"], "Built", "Author SDK generation result")
        sdk = Path(result["authorPlugin"]).resolve(strict=True)
        require(
            sdk.is_relative_to(host / "Saved/ModTools/DevelopmentSDK") and (sdk / f"{sdk.name}.uplugin").is_file(),
            f"SDK did not publish a copy-ready plugin at the established output path: {sdk}",
        )
    require(not any((sdk / "Resources").rglob("*.py")), "The author SDK contains Python packaging scripts")
    (context.run_dir / "AuthorSDK.json").write_bytes(encode({"plugin": str(sdk), "editorOnly": editor_only}))


def author_context():
    context = TestContext()
    if context.platform not in {"Win64", "Mac"}:
        cancel_test("Author SDK generation and Mod packaging support Windows and macOS hosts.")
    return context


def copy_path(path):
    if os.name != "nt":
        return path
    value = str(path)
    if value.startswith("\\\\?\\"):
        return value
    if value.startswith("\\\\"):
        return "\\\\?\\UNC\\" + value[2:]
    return "\\\\?\\" + value


def create_mod(context, *, with_toolchains):
    context.require_stage("AuthorSDK")
    sdk = Path(read_json(context.run_dir / "AuthorSDK.json")["plugin"])
    root = Path.cwd() / PROJECT
    shutil.copytree(
        copy_path(sdk),
        copy_path(root / "Plugins" / sdk.name),
        ignore=None if with_toolchains else shutil.ignore_patterns("Toolchains"),
    )
    project = root / f"{PROJECT}.uproject"
    project.write_bytes(encode({"FileVersion": 3, "DisableEnginePluginsByDefault": True}))
    write_hook(root, "Public/AuthorProbeHook.h", "UAuthorProbeHook")
    return project


def write_hook(root, relative, class_name):
    header = root / "Source" / PROJECT / relative
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text(
        f'''#pragma once
#include "ModTestActor.h"
#include "{header.stem}.generated.h"

UCLASS()
class {class_name} : public UModTestActorModBehavior
{{
    GENERATED_BODY()
public:
    void Hook_PostChangeValue() override {{}}
}};
''',
        encoding="utf-8",
    )


def package(context, project, *, extensions=None, env=None):
    work = project.parent / "Saved/ModPackaging/Probe"
    work.mkdir(parents=True)
    archive = project.parent / "Saved/PackagedMods" / f"{PROJECT}-1.0.0.mod"
    request = work / "Request.json"
    request.write_bytes(
        encode(
            {
                "format": "UMF.ModPackageBuildRequest",
                "schemaVersion": 0,
                "packageProject": True,
                "pluginName": PROJECT,
                "modVersion": "1.0.0",
                "cookTarget": "",
                "extensionsFile": str(extensions) if extensions else "",
                "outputFile": str(archive),
                "timeoutMinutes": 5,
            }
        )
    )
    process = run(
        [
            editor_command(context),
            project,
            "-run=ModPackage",
            f"-Request={request}",
            "-Unattended",
            "-NullRHI",
            "-NoSound",
            "-NoSplash",
            "-NoP4",
            "-stdout",
            "-FullStdOutLogOutput",
            "-ddc=InstalledNoZenLocalFallback",
            *headless_editor_args(context),
        ],
        cwd=project.parent,
        env=env,
    )
    result = work / "Result.json"
    require(
        result.is_file(), f"Mod packaging did not report a result (exit {process.returncode})\n{process.stdout[-6000:]}"
    )
    return process, read_json(result), archive


def read_wasm_package(archive):
    """Independently verify the v1 program index, byte ranges and adapter metadata."""
    header = struct.Struct("<8sHHI5Q")
    with archive.open("rb") as stream:
        magic, version, flags, size, start, length, offset, index_size, total = header.unpack(stream.read(header.size))
        expect_equal(
            (magic, version, flags, size, start), (b"UMFMOD\0\0", 1, 0, header.size, header.size), "Mod header"
        )
        expect_equal(total, archive.stat().st_size, "Archive byte count")
        expect_equal(offset + index_size, total, "Final archive index")
        require(0 < length <= 1024 * 1024 and 0 < index_size <= 64 * 1024 * 1024, "Invalid JSON section size")
        require(8 <= offset - start - length <= 64 * 1024 * 1024, "Invalid program section size")
        raw = stream.read(length)
        stream.seek(offset)
        index = json.loads(stream.read(index_size))
        expect_equal(set(index), {"manifestSha256", "programs"}, "Only program files in a code-only Mod")
        expect_equal(index["manifestSha256"], digest(raw), "Manifest SHA-256")
        stream.seek(start + length)
        programs = {}
        for entry in index["programs"]:
            expect_equal(set(entry), {"executorId", "path", "size", "sha256"}, "Program index fields")
            expect_equal(entry["executorId"], "Wasm", "Program executor")
            path, length = entry["path"], entry["size"]
            require(path not in programs, f"Duplicate program file {path}")
            require(type(length) is int and 0 < length <= offset - stream.tell(), f"Invalid program size for {path}")
            payload = stream.read(length)
            expect_equal(len(payload), length, f"Program byte count for {path}")
            expect_equal(digest(payload), entry["sha256"], f"Program SHA-256 for {path}")
            programs[path] = payload
        expect_equal(stream.tell(), offset, "Every program byte belongs to exactly one declared file")
    expect_equal(set(programs), {"Main.wasm", "Program.json"}, "Wasm module and adapter metadata only")
    expect_equal(programs["Main.wasm"][:8], b"\0asm\1\0\0\0", "Core WASM binary")
    expect_equal(
        json.loads(programs["Program.json"]), {"target": "wasm32", "module": "umf.v1", "abiVersion": 1}, "WASM ABI"
    )
    manifest = json.loads(raw)
    require("target" not in manifest, "A code-only Mod must not declare a cook target")
    require("wasmProgram" not in manifest, "Wasm metadata belongs in the executor's program files")
    expect_equal((manifest["format"], manifest["schemaVersion"]), ("UMF.ModPackage", 1), "Manifest identity")
    (implementation,) = manifest["implementations"]
    expect_equal(implementation["executorId"], "Wasm", "C++ implementation backend")
    expect_equal(implementation["entry"], "umf_create_UAuthorProbeHook", "Generated WASM factory")
    return manifest


def compile_with_sdk():
    context = author_context()
    project = create_mod(context, with_toolchains=True)
    editor_only = read_json(context.run_dir / "AuthorSDK.json").get("editorOnly", False)
    missing = str(project.parent / "UnusableExternalToolchain")
    environment = {**os.environ, "LINUX_MULTIARCH_ROOT": missing, "UE_SDKS_ROOT": missing}
    process, result, archive = package(context, project, env=environment)
    if editor_only:
        require_failure(process, result, archive, "Failed to compile ")
        response = project.parent / "Saved/ModPackaging/Probe/Wasm/arguments.rsp"
        require(
            f"unknown command group '@{response.as_posix()}'" in process.stdout,
            f"The SDK compiler probe did not receive the current response file {response}",
        )
        object_file = response.with_name("unit-0.o")
        expect_equal(
            response.read_text(encoding="utf-8").splitlines()[-2:],
            ['"-o"', f'"{object_file.as_posix()}"'],
            "The first object belongs to the current WASM packaging directory",
        )
        return
    output_of(process, "Package the Mod with the copied author SDK")
    expect_equal((result["status"], Path(result["artifact"])), ("Packaged", archive), "Mod packaging result")
    manifest = read_wasm_package(archive)
    contracts = manifest["extensions"]["contracts"]
    require(
        any(
            contract["id"] == "hook/ue.common.modtestactor/change-value" and contract["signature"]
            for contract in contracts
        ),
        "The Mod did not infer the ChangeValue Hook contract and signature from its Source header",
    )


def require_failure(process, result, archive, diagnostic):
    require(process.returncode != 0 and result["status"] == "Failed", f"Accepted an invalid Mod: {result}")
    require(diagnostic in result.get("error", ""), f"Expected {diagnostic!r} in the packaging failure: {result}")
    require(not archive.exists(), f"Failed packaging published {archive}")


def expect_rejection(context, project, diagnostic, *, extensions=None):
    require_failure(*package(context, project, extensions=extensions), diagnostic)


def damaged_sdk():
    context = author_context()
    project = create_mod(context, with_toolchains=False)
    expect_rejection(context, project, "Missing SDK wasm32 compiler or runtime dependency:")


def invalid_source(case):
    context = author_context()
    project = create_mod(context, with_toolchains=False)
    root = project.parent
    extensions = None
    if case == "Binary":
        native = root / "Native"
        native.mkdir()
        (native / "Extension.dll").write_bytes(b"MZ")
        diagnostic = "Unsupported file in the native source directory"
    elif case == "CaseCollision":
        write_hook(root, "Private/authorprobehook.h", "UConflictingHook")
        diagnostic = "once after the other headers."
    elif case == "Oversize":
        header = root / "Source" / PROJECT / "Public/TooLarge.h"
        with header.open("wb") as stream:
            stream.truncate((16 << 20) + 1)
        diagnostic = "Could not read native source"
    elif case == "Traversal":
        extensions = root / "Extensions.json"
        extensions.write_bytes(encode({"schemaVersion": 0, "content": [{"asset": f"/{PROJECT}/../Outside.Outside"}]}))
        diagnostic = "Invalid extension manifest, SDK contract, or asset path."
    else:
        raise ValueError(f"Unknown source validation case: {case}")
    expect_rejection(context, project, diagnostic, extensions=extensions)
