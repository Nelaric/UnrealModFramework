# Copyright (c) 2026 Nelaric Contributors
"""Exercise the SDK generator and the Mod editor's packaging commandlet."""

import json
import os
import shutil
from pathlib import Path

from .Automation import editor_command
from .PackagingV5 import PUBLISHED_TARGETS, Archive, encode
from .TestContext import TestContext, cancel_test, expect_equal, output_of, read_json, require, run

PROJECT = "AuthorProbe"
EDITOR_ONLY_DIAGNOSTIC = "Game targets are not currently supported from this engine distribution."


def build_editor_fixture(context):
    """Compile the actual packager for CI's Editor distribution without Game support."""
    root = context.run_dir / "AuthorFixture"
    sdk = root / "Plugins/AuthorFixtureSDK"
    sdk.mkdir(parents=True)
    runtime = context.root.parent / "ModRuntime"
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

    settings = json.dumps(
        {"sdkVersion": "1.0.0", "gameProject": {"projectName": "TestSuite"}, "extensions": [], "types": []}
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
                "Modules": [{"Name": "DevelopmentEditor", "Type": "Editor", "LoadingPhase": "Default"}],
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
    shutil.copy2(runtime / "Source/Runtime/ModLoader/Public/ModExtensionABI.h", includes)
    client = sdk / "Native/Source/ModClient.cpp"
    client.parent.mkdir(parents=True)
    client.write_text('#include "GameNativeSDK.h"\n', encoding="utf-8")
    if context.platform == "Win64":
        compiler = sdk / "Resources/Toolchains/Windows/bin/x86_64-w64-mingw32-clang++.exe"
        compiler.parent.mkdir(parents=True)
        # The packager runs this executable, which rejects compiler arguments with a recognizable message.
        shutil.copy2(context.tool("ModBuildTool"), compiler)
    return sdk


def prepare_author_sdk(context):
    host = context.built_host()
    process = run(
        context.tool_command(
            "ModSDKTool",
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
                "schemaVersion": 5,
                "packageProject": True,
                "pluginName": PROJECT,
                "modVersion": "1.0.0",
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
        ],
        cwd=project.parent,
        env=env,
    )
    result = work / "Result.json"
    require(
        result.is_file(), f"Mod packaging did not report a result (exit {process.returncode})\n{process.stdout[-6000:]}"
    )
    return process, read_json(result), archive


def compile_with_sdk():
    context = author_context()
    project = create_mod(context, with_toolchains=True)
    editor_only = read_json(context.run_dir / "AuthorSDK.json").get("editorOnly", False)
    if editor_only and context.platform != "Win64":
        cancel_test("This Editor SDK omits Game targets, and the compiler probe is available on Windows.")
    missing = str(project.parent / "UnusableExternalToolchain")
    environment = {**os.environ, "LINUX_MULTIARCH_ROOT": missing, "UE_SDKS_ROOT": missing}
    process, result, archive = package(context, project, env=environment)
    if editor_only:
        require_failure(process, result, archive, "Native compiler failed for")
        require(
            any(message in process.stdout for message in ("Unknown command '-x'", "unknown command group -x")),
            "The packager did not run the supplied SDK compiler probe",
        )
        return
    output_of(process, "Package the Mod with the copied author SDK")
    expect_equal((result["status"], Path(result["artifact"])), ("Packaged", archive), "Mod packaging result")
    published = Archive.read(archive)
    expect_equal(published.kind, 2 if context.platform == "Win64" else 1, "Author SDK target group")
    published.verify_targets()
    published.verify_payloads()
    for target, group in zip(PUBLISHED_TARGETS[published.kind], published.groups, strict=True):
        expect_equal([entry["path"] for entry in group["entries"]], [f"Native/Extension{target.library}"], target.name)
    contracts = json.loads(published.manifest)["extensions"]["contracts"]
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
    if context.platform != "Win64":
        cancel_test("This case removes the compiler shipped in the Windows author SDK.")
    project = create_mod(context, with_toolchains=False)
    expect_rejection(context, project, "Missing SDK native compiler or ABI headers for Win64")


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
        extensions.write_bytes(encode({"schemaVersion": 2, "content": [{"asset": f"/{PROJECT}/../Outside.Outside"}]}))
        diagnostic = "Invalid extension manifest, SDK contract, or asset path."
    else:
        raise ValueError(f"Unknown source validation case: {case}")
    expect_rejection(context, project, diagnostic, extensions=extensions)
