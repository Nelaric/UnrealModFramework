# Copyright (c) 2026 Nelaric Contributors
"""Match one discovered Python identity to its actual Unreal Automation result."""

import json
import os
import re
import subprocess
from pathlib import Path

from .TestContext import TestContext, not_run, read_json, require
from .TestRunner import APPLE_PLATFORMS, discover_tests


def headless_editor_args(context):
    # Match the metadata exporter on Mac runners without a window server.
    if context.platform == "Mac":
        return ("-skipminspeccheck", "-buildmachine", "-notracethreading")
    return ()


def editor_command(context, engine=None):
    binaries = (engine if engine is not None else context.engine()) / "Binaries" / context.platform
    executable = (
        binaries
        / {
            "Win64": "UnrealEditor-Cmd.exe",
            "Linux": "UnrealEditor",
            "LinuxArm64": "UnrealEditor",
            "Mac": "UnrealEditor.app/Contents/MacOS/UnrealEditor",
        }[context.platform]
    )
    require(executable.is_file(), f"Editor executable is unavailable: {executable}")
    return executable


def automation_filter(context: TestContext, category: str) -> str:
    """Run only the current job's selected Editor IDs in each shared automation process."""
    prefix = f"Nelaric.TestSuite.{category}"
    # Authoring creates the asset for a selected Blueprint case in a separate fixture project.
    if category == "Authoring":
        return prefix
    if os.environ.get("CI_TARGET", "").endswith("-editor"):
        cases = json.loads(os.environ["CI_EDITOR_CASES"])
    elif context.platform in APPLE_PLATFORMS:
        cases = [name for name, _ in discover_tests(context.root, "Editor", context.platform)]
    else:
        return prefix
    names = [name for name in cases if name.split(".", 2)[1] == "Editor"]
    require(names, "Cannot run automation without selected Editor cases")
    require(all(re.fullmatch(r"[A-Za-z0-9_.]+", name) for name in names), "Unsafe automation case ID")
    # RunTests normally uses substring matching. Anchor both ends to avoid running similarly named cases.
    return "+".join(f"^{prefix}.{name}$" for name in names)


def run_automation(context, project, category, env=None):
    directory = context.run_dir / f"Automation-{category}"
    report = directory / "Report/index.json"
    log = directory / "Editor.log"
    directory.mkdir()
    commands = f"Automation RunTests {automation_filter(context, category)},Automation SoftQuit"
    exec_argument = f"-ExecCmds={commands}"
    if context.platform == "Mac" and "$" in commands:
        # LaunchMac converts dollar signs to quotes before parsing ExecCmds, cutting off SoftQuit.
        # UE expands command line files later, preserving the exact test filters and the quit command.
        command_file = directory / "Automation.txt"
        command_file.write_text(f'-ExecCmds="{commands}"\n', encoding="utf-8")
        exec_argument = f"-CmdLineFile={command_file}"
    command = [
        editor_command(context),
        project,
        "-Unattended",
        "-NullRHI",
        "-NoSound",
        "-NoSplash",
        "-NoLiveCoding",
        "-NoPause",
        "-stdout",
        "-FullStdOutLogOutput",
        "-ddc=InstalledNoZenLocalFallback",
        # UE 5.6 editor analytics reads GShaderCompilerStats even when NoShaderCompile leaves it null.
        "-ini:EditorSettings:[/Script/UnrealEd.AnalyticsPrivacySettings]:bSendUsageData=False",
        *headless_editor_args(context),
        exec_argument,
        f"-ReportExportPath={report.parent}",
        f"-abslog={log}",
        f"-UserDir={directory / 'User'}",
    ]
    with (directory / "Process.log").open("wb") as stream:
        result = subprocess.run(
            command, cwd=project.parent, stdout=stream, stderr=subprocess.STDOUT, check=False, env=env
        )
    print(f"{category} Editor exited with {result.returncode}", flush=True)
    if not report.is_file() or result.returncode:
        transcript = log if log.exists() else directory / "Process.log"
        diagnostic = transcript.read_text(encoding="utf-8", errors="replace")[-6000:]
        require(report.is_file(), f"UE Automation did not write {report}\n{diagnostic}")
        require(
            any(test["state"] == "Fail" for test in read_json(report)["tests"]),
            f"Editor exited with {result.returncode} without reporting a failed test\n{diagnostic}",
        )


def expect_automation(script, generated=False, category=None):
    context = TestContext()
    require(context.target_type == "Editor", "UE Automation requires the Editor target")
    relative = Path(script).resolve().relative_to(context.root / "Source").with_suffix("")
    module, classification, scripts, *case = relative.parts
    require(classification == "Editor" and scripts == "TestScripts", f"Invalid Automation script: {script}")
    category = category or ("Host" if generated else "Runtime")
    path = ".".join(("Nelaric", "TestSuite", category, module, classification, *case))
    report_path = context.run_dir / f"Automation-{category}/Report/index.json"
    if not report_path.is_file():
        context.require_stage(category + "Automation")
    results = [test for test in read_json(report_path)["tests"] if test["fullTestPath"] == path]
    if not results:
        context.require_stage(category + "Automation")
    check_case(path, results)


def check_case(path, results):
    require(len(results) == 1, f"Expected one executed UE Automation case for {path}; found {len(results)}")
    result = results[0]
    if result["state"] in {"NotRun", "Skipped", "InProcess"}:
        not_run(f"UE Automation did not finish {path} (state {result['state']})")
    entries = [entry["event"] for entry in result["entries"]]
    require(
        result["state"] == "Success" and result["errors"] == 0 and result["deviceInstance"],
        f"UE Automation {path} finished in state {result['state']}\n"
        + "\n".join(entry["message"] for entry in entries),
    )
    for entry in entries:
        if entry["message"].startswith("Measurement "):
            print(entry["message"])
