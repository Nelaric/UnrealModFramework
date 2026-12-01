# Copyright (c) 2026 Nelaric Contributors
"""Match one discovered Python identity to its actual Unreal Automation result."""

from pathlib import Path
import subprocess

from .TestContext import TestContext, read_json, require


def editor_command(context):
    binaries = context.engine() / "Binaries" / context.platform
    executable = binaries / {
        "Win64": "UnrealEditor-Cmd.exe",
        "Linux": "UnrealEditor",
        "Mac": "UnrealEditor.app/Contents/MacOS/UnrealEditor",
    }[context.platform]
    require(executable.is_file(), f"Editor executable is unavailable: {executable}")
    return executable


def run_automation(context, project, category):
    directory = context.run_dir / f"Automation-{category}"
    report = directory / "Report/index.json"
    log = directory / "Editor.log"
    if not directory.exists():
        command = [editor_command(context), project, "-Unattended", "-NullRHI", "-NoSound", "-NoSplash",
                   "-NoLiveCoding", "-NoPause", "-stdout", "-FullStdOutLogOutput",
                   "-ddc=InstalledNoZenLocalFallback",
                   f"-ExecCmds=Automation RunTests Nelaric.TestSuite.{category}",
                   "-TestExit=Automation Test Queue Empty", f"-ReportExportPath={report.parent}",
                   f"-abslog={log}", f"-UserDir={directory / 'User'}"]
        directory.mkdir()
        with (directory / "Process.log").open("wb") as stream:
            subprocess.run(command, cwd=project.parent, stdout=stream, stderr=subprocess.STDOUT, check=False)
    if not report.is_file():
        transcript = log if log.exists() else directory / "Process.log"
        raise AssertionError(f"UE Automation did not write {report}\n"
                             f"{transcript.read_text(encoding='utf-8', errors='replace')[-6000:]}")
    return read_json(report)


def expect_automation(script, generated=False):
    context = TestContext()
    require(context.target_type == "Editor", "UE Automation requires the Editor target")
    relative = Path(script).resolve().relative_to(context.root / "Source").with_suffix("")
    module, classification, scripts, *case = relative.parts
    require(classification == "Editor" and scripts == "TestScripts", f"Invalid Automation script: {script}")
    category = "Host" if generated else "Runtime"
    path = ".".join(("Nelaric", "TestSuite", category, module, classification, *case))
    project = context.built_host() / context.project.name if generated else context.project
    report = run_automation(context, project, category)
    results = [test for test in report["tests"] if test["fullTestPath"] == path]
    require(len(results) == 1, f"Expected one executed UE Automation case for {path}; found {len(results)}")
    result = results[0]
    entries = [entry["event"] for entry in result["entries"]]
    require(result["state"] == "Success" and result["errors"] == 0 and result["deviceInstance"],
            f"UE Automation {path} finished in state {result['state']}\n" +
            "\n".join(entry["message"] for entry in entries))
    for entry in entries:
        if entry["message"].startswith("Measurement "):
            print(entry["message"])
