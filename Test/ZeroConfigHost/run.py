# Copyright (c) 2026 Nelaric Contributors
"""Exercise first-time ModRuntime integration on a template-style UE project."""

import argparse
import json
import os
import platform
import shutil
import subprocess
import time
import uuid
from pathlib import Path


HERE = Path(__file__).resolve().parent
PLUGIN = HERE.parents[1] / "UnrealModFramework/Plugins/ModRuntime"
PROJECT = "ZeroConfigHost"
TOOLS = ("ModBuildTool", "ModHeaderTool", "ModSourceTool", "ModSDKTool")


def run(command, work, name, expected_error=""):
    log = work / f"{name}.log"
    print(f"{name}: {log}", flush=True)
    with log.open("w", encoding="utf-8") as output:
        result = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, timeout=14400, check=False)
    if expected_error:
        if result.returncode == 0 or expected_error not in log.read_text(encoding="utf-8", errors="replace"):
            raise RuntimeError(f"Expected {expected_error!r}. See {log}")
    elif result.returncode:
        raise RuntimeError(f"{name} failed ({result.returncode}). See {log}")


def json_file(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def automate(editor, project, work, name, test_name, *flags):
    report = work / name
    run([editor, project, f"-ExecCmds=Automation RunTests {test_name};SoftQuit",
         "-TestExit=Automation Test Queue Empty", "-unattended", "-nullrhi", "-noP4", "-nosound",
         "-ddc=InstalledNoZenLocalFallback", "-stdout", f"-ReportExportPath={report}", *flags], work, name)
    assert any(test["fullTestPath"] == test_name and test["state"] == "Success"
               for test in json_file(report / "index.json")["tests"]), report


def check_cancellation(command, work):
    log = work / "development-cancel.log"
    with log.open("w", encoding="utf-8") as output:
        process = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 30
            while '"stage":"BuildHost"' not in log.read_text(encoding="utf-8", errors="replace"):
                if process.poll() is not None or time.monotonic() > deadline:
                    raise RuntimeError(f"Build did not acquire its lock. See {log}")
                time.sleep(0.1)
            run(command, work, "development-concurrent", expected_error="Cannot lock output")
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=30)
        assert process.returncode != 0, log


def check_editor_update(editor, uproject, engine, ue_platform, arch, mbt, mdt, work, expected):
    output = uproject.parent / "Saved/ModTools/DevelopmentKit"
    task_id = uuid.uuid4().hex
    directory = output / "Tasks" / task_id
    directory.mkdir(parents=True)
    (directory / "FixtureCloseAfterResume").touch()
    task_file = directory / "Task.json"
    flags = ["-Unattended", "-NullRHI", "-NoP4", "-NoSound"]
    launch = [editor, uproject, f"-UmfFixtureTask={task_id}",
              "-ExecCmds=Automation RunTests Nelaric.ZeroConfigHost.ConsentAndClose;SoftQuit",
              "-TestExit=Automation Test Queue Empty", "-SkipCompile", "-stdout", *flags]
    witness = uproject.parent / f"Intermediate/ModTools/EditorState/{PROJECT}Editor/{ue_platform}/Development/{arch}.json"
    with (work / "editor-before-update.log").open("w", encoding="utf-8") as log:
        with subprocess.Popen(launch, stdout=log, stderr=subprocess.STDOUT) as process:
            task_file.write_text(json.dumps({"format": "UMF.EditorSdkTask", "schemaVersion": 1, "taskId": task_id,
                                            "engine": str(engine), "project": str(uproject),
                                            "target": PROJECT + "Editor", "configuration": "Development",
                                            "platform": ue_platform, "architecture": arch,
                                            "outputDirectory": str(output), "sdkTool": str(mdt),
                                            "editorPid": process.pid, "editorExecutable": str(editor),
                                            "editorFlags": flags, "log": str(directory / "Build.log"),
                                            "modules": json_file(witness)["modules"], "stage": "Pending",
                                            "hostUpdates": 0, "editorRestarts": 0}), encoding="utf-8")
            run([mbt, "editor-sdk-task", "--task", task_file], work, "editor-sdk-update")
            assert process.wait(timeout=30) == 0
    task = json_file(task_file)
    assert task["stage"] == "Completed" and task["hostState"] == "UpToDate", task
    assert task["hostUpdates"] == 1 and task["editorRestarts"] == 1 and task["editorPid"] != process.pid, task
    contract = json_file(Path(task["result"]["bundle"]) / "Contract/SdkContract.json")
    for field in ("contractHash", "projectionHash", "nativeABIHash"):
        assert contract[field] == expected[field], field


def test(engine, tools, libclang, work):
    system = platform.system()
    ue_platform, dotnet_os = {"Windows": ("Win64", "win"), "Darwin": ("Mac", "mac"),
                              "Linux": ("Linux", "linux")}[system]
    arch = "arm64" if platform.machine().lower() in {"arm64", "aarch64"} else "x64"
    suffix = ".exe" if system == "Windows" else ""
    dotnet = sorted((engine / "Binaries/ThirdParty/DotNet").glob(f"*/{dotnet_os}-{arch}/dotnet{suffix}"))[-1]
    ubt = engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll"
    host = work / "Host"
    shutil.copytree(HERE / "Source", host / "Source", ignore=shutil.ignore_patterns("ZeroConfigExports*"))
    uproject = host / f"{PROJECT}.uproject"
    shutil.copy2(HERE / uproject.name, uproject)
    plugin = host / "Plugins/ModRuntime"
    shutil.copytree(PLUGIN, plugin, ignore=shutil.ignore_patterns("Intermediate", "Binaries", "build", "obj",
                                                                "*.csproj.props"))
    for file in HERE.glob("ZeroConfigBlueprintFixture.*"):
        shutil.copy2(file, plugin / "Source/Editor/BlueprintIntegration/Private")
    shutil.copy2(HERE / "ZeroConfigEditorSdkFixture.cpp", plugin / "Source/Editor/ModRuntimeEditor/Private")
    installed = plugin / "Tools/build"
    for tool in TOOLS:
        executable = tool + suffix
        nested = tools / tool / executable
        source = nested if nested.is_file() else tools / executable
        destination = installed / tool / executable
        destination.parent.mkdir(parents=True)
        shutil.copy2(source, destination)
        if tool == "ModSDKTool":
            shutil.copytree(source.parent / "Licenses", destination.parent / "Licenses")
    (installed / f"libclang-{system}-{arch}.path").write_text(str(libclang) + "\n", encoding="utf-8")
    original_rules = (host / f"Source/{PROJECT}/{PROJECT}.Build.cs").read_bytes()
    target = [dotnet, ubt, PROJECT + "Editor", ue_platform, "Development", f"-Architecture={arch}",
              f"-Project={uproject}", "-NoEngineChanges", "-NoUBA", "-MaxParallelActions=4", "-WaitMutex"]
    run(target, work, "template-editor")
    editor_name = {"Windows": "UnrealEditor-Cmd.exe", "Darwin": "UnrealEditor.app/Contents/MacOS/UnrealEditor",
                   "Linux": "UnrealEditor"}[system]
    editor = engine / "Binaries" / ue_platform / editor_name
    export_options = [editor, uproject, "-run=ModExportOptions", "-nullrhi", "-unattended", "-nop4", "-nosound",
                      "-ddc=InstalledNoZenLocalFallback", "-stdout"]
    defaults = work / "defaults.json"
    run([*export_options, f"-Output={defaults}"], work, "metadata-defaults")
    options = json_file(defaults)["Options"]
    assert options["APIThreads"] == ["GameThread"] and options["EventSourceScopes"] == ["World"], options
    temporary_config = host / "Config/DefaultGameMod.ini"
    temporary_config.parent.mkdir(exist_ok=True)
    temporary_config.write_text("[ModExportMetadata]\nAPIThreads=\n!EventPublishRules=ClearArray\n",
                                encoding="utf-8")
    cleared = work / "cleared.json"
    run([*export_options, f"-Output={cleared}"], work, "metadata-cleared")
    options = json_file(cleared)["Options"]
    assert options["APIThreads"] == [] and options["EventPublishRules"] == [], options
    temporary_config.unlink()
    empty_blueprints = work / "blueprints-empty.json"
    run([editor, uproject, "-run=ModExportBlueprints", f"-Output={empty_blueprints}",
         "-unattended", "-nullrhi", "-nop4", "-nosound", "-ddc=InstalledNoZenLocalFallback", "-stdout"],
        work, "metadata-no-blueprints")
    assert json_file(empty_blueprints)["types"] == [], empty_blueprints
    run([editor, uproject, "-run=ZeroConfigBlueprintFixture", "-nullrhi", "-unattended", "-nop4", "-nosound",
         "-ddc=InstalledNoZenLocalFallback", "-stdout"], work, "prepare-blueprint")
    assert (host / "Content/Blueprints/BP_ZeroConfigExports.uasset").is_file()
    result = host / "Saved/ModTools/DevelopmentKit/Result.json"
    automate(editor, uproject, work, "editor-sdk", "Nelaric.ZeroConfigHost.EditorSdk")
    interactive = json_file(result)
    kit = Path(interactive["bundle"])
    assert "gameLinkReceipt" not in interactive, interactive
    task_dir = result.parent / "Tasks" / interactive["taskId"]
    task = json_file(task_dir / "Task.json")
    assert task["stage"] == "Completed" and task["hostState"] == "UpToDate", task
    assert task["hostUpdates"] == 0 and task["editorRestarts"] == 0, task
    manifest = json_file(kit / "Manifest.json")
    assert manifest["capabilities"]["authorEditorBuilt"] and not manifest["capabilities"]["gameSdkRuntimeBuilt"]
    contract = json_file(kit / "Contract/SdkContract.json")
    assert len(contract["apis"]) == 1 and "hostBlueprint" in contract["apis"][0], contract
    assert sorted(entry["kind"] for entry in contract["extensions"]) == ["Event", "Hook"], contract
    commandlet = work / "blueprints-commandlet.json"
    run([editor, uproject, "-run=ModExportBlueprints", f"-Output={commandlet}",
         "-unattended", "-nullrhi", "-nop4", "-nosound", "-ddc=InstalledNoZenLocalFallback", "-stdout"],
        work, "metadata-commandlet")
    assert json_file(task_dir / "BlueprintExports.json") == json_file(commandlet)
    generations = host / "Intermediate/ModTools/SdkContracts/Generated"
    batches = [json_file(path) for path in generations.rglob("*.generated-artifacts.json")]
    assert len(batches) == 2
    for batch in batches:
        assert batch["purpose"] == "SdkContract"
        assert {unit["role"] for unit in batch["compilationUnits"]} == {"ClientSource"}
    mbt = installed / f"ModBuildTool/ModBuildTool{suffix}"
    run([mbt, "editor-sdk-task", "--task", task_dir / "Task.json"], work, "editor-sdk-duplicate",
        expected_error="already been claimed")
    automate(editor, uproject, work, "editor-sdk-repeat", "Nelaric.ZeroConfigHost.EditorSdk")
    assert Path(json_file(result)["bundle"]) == kit
    automate(editor, uproject, work, "metadata-dirty-blueprint", "Nelaric.ZeroConfigHost.DirtyBlueprint")
    run(target, work, "raw-blueprint-guard", expected_error="This project uses ModRuntime host exports")
    for source in (HERE / f"Source/{PROJECT}").glob("ZeroConfigExports*"):
        shutil.copy2(source, host / f"Source/{PROJECT}" / source.name)
    run(target, work, "raw-editor-guard", expected_error="This project uses ModRuntime host exports")

    automate(editor, uproject, work, "editor-sdk-cancel-update", "Nelaric.ZeroConfigHost.EditorSdk",
             "-UmfExpectCancelledEditorSdk")
    assert Path(json_file(result)["bundle"]) == kit

    mdt = installed / f"ModSDKTool/ModSDKTool{suffix}"
    command = [mdt, "build-development", "--engine", engine, "--project", uproject]
    run(command, work, "development")
    first = json_file(result)
    kit = Path(first["bundle"])
    manifest = json_file(kit / "Manifest.json")
    evidence = json_file(kit / "Build/DevelopmentGame.json")
    assert manifest["pluginName"] == PROJECT + "ModSDK", manifest
    assert manifest["capabilities"]["gameSdkRuntimeBuilt"], manifest
    assert Path(first["gameProject"]).is_file() and Path(first["gameLinkReceipt"]).is_file(), first
    assert evidence["link"]["target"] == PROJECT and evidence["link"]["binaries"], evidence
    contract = json_file(kit / "Contract/SdkContract.json")
    mixed_contract = contract
    assert len(contract["apis"]) == 2 and sum("hostBlueprint" in api for api in contract["apis"]) == 1, contract
    assert any("worldSubsystemSignature" in item for item in contract["types"]), contract
    assert sorted(entry["kind"] for entry in contract["extensions"]) == ["Event", "Event", "Hook", "Hook"], contract
    assert (host / f"Source/{PROJECT}/{PROJECT}.Build.cs").read_bytes() == original_rules
    for file in (host / f"{PROJECT}.modexport", host / "Config/DefaultGameMod.ini", host / "Config/ModSDK.json"):
        assert not file.exists(), file
    staging_project = Path(first["workspace"]) / "p/Host" / uproject.name
    automate(editor, staging_project, work, "hook-dispatch", "Nelaric.ZeroConfigHost.HookDispatch")

    run(command, work, "development-repeat")
    assert Path(json_file(result)["bundle"]) == kit
    check_cancellation(command, work)
    assert Path(json_file(result)["bundle"]) == kit

    source = host / f"Source/{PROJECT}/ZeroConfigExports.h"
    original = source.read_bytes()
    source.write_bytes(original.replace(b"\tMOD_EXPORT_HOOK()", b"\tMOD_EXPORT_HOOK(Unknown)"))
    run(command, work, "development-invalid", expected_error="MOD_EXPORT_HOOK")
    assert Path(json_file(result)["bundle"]) == kit
    source.write_bytes(original)
    run(command, work, "development-recovery")
    assert Path(json_file(result)["bundle"]) == kit

    for cpp in source.parent.glob("ZeroConfigExports*"):
        cpp.unlink()
    run(command, work, "development-remove")
    current = Path(json_file(result)["bundle"])
    assert current != kit and kit.is_dir()
    contract = json_file(current / "Contract/SdkContract.json")
    assert len(contract["apis"]) == 1 and "hostBlueprint" in contract["apis"][0], contract
    assert sorted(entry["kind"] for entry in contract["extensions"]) == ["Event", "Hook"], contract
    generated = (staging_project.parent / "Intermediate/ModTools/ModHeaderTool/Generated" /
                 PROJECT / ue_platform / "Development" / arch)
    assert not list((generated / "Diagnostics/HookSources").rglob("ZeroConfigExports.cpp"))
    assert (host / f"Source/{PROJECT}/{PROJECT}.Build.cs").read_bytes() == original_rules
    (host / f"{PROJECT}.modexport").write_text(json.dumps({"ExcludeModules": [PROJECT]}), encoding="utf-8")
    run(command, work, "development-exclude", expected_error="Declare at least one supported API, Hook or Event")
    assert Path(json_file(result)["bundle"]) == current
    assert not list((generated / "Host").rglob("*.modabi.cpp"))
    (host / f"{PROJECT}.modexport").unlink()
    for file in (HERE / f"Source/{PROJECT}").glob("ZeroConfigExports*"):
        shutil.copy2(file, source.parent / file.name)
    launch_editor = editor.with_name("UnrealEditor.exe") if system == "Windows" else editor
    check_editor_update(launch_editor, uproject, engine, ue_platform, arch, mbt, mdt, work, mixed_contract)
    print("Zero-configuration Editor and Game development kit checks passed.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--tools", type=Path, required=True)
    parser.add_argument("--libclang", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    args = parser.parse_args()
    work = args.work.resolve()
    work.mkdir(parents=True)
    (work / "Temp").mkdir()
    os.environ.update({name: str(work / "Temp") for name in ("TMPDIR", "TEMP", "TMP")})
    engine = args.engine.resolve(strict=True)
    if (engine / "Engine").is_dir():
        engine /= "Engine"
    test(engine, args.tools.resolve(strict=True), args.libclang.resolve(strict=True), work)


if __name__ == "__main__":
    main()
