# Copyright (c) 2026 Nelaric Contributors
"""Exercise the lexical MHT front end with independent source inputs."""

import json
from pathlib import Path

from .TestContext import TestContext, output_of, require, run


def scan(source, directory="Scan"):
    context = TestContext()
    tool = context.tool("ModHeaderTool")
    root = Path.cwd() / directory
    module = root / "Source/Probe"
    module.mkdir(parents=True, exist_ok=True)
    project = root / "Probe.uproject"
    project.write_text('{"FileVersion": 3, "Modules": [{"Name": "Probe", "Type": "Runtime"}]}\n', encoding="utf-8")
    (module / "Probe.Build.cs").write_text(
        "using UnrealBuildTool;\npublic class Probe : ModuleRules { public Probe(ReadOnlyTargetRules T) : base(T) {} }\n",
        encoding="utf-8",
    )
    (module / "Probe.h").write_text(source, encoding="utf-8", newline="\n")
    # RATIONALE: Isolate lexical validation with a controlled option snapshot.
    # Host generation uses the Editor and native build metadata bundle.
    choices = {
        "APIScopes": ["World", "Player"],
        "APIThreads": ["GameThread"],
        "APIPermissions": [],
        "EventSourceScopes": ["World"],
        "EventPublishRules": ["Immediate", "NextTick"],
        "EventUnsubscribeRules": ["Immediate"],
        "HookStages": ["Pre", "On", "Post"],
        "HookOperations": ["ModifyInputs", "Cancel", "Replace"],
        "ExtensionAuthorities": ["Server"],
    }
    export_headers = tool.parents[3] / "Source/Runtime/ExportMetadata/Public"
    if (export_headers / "ModSourceFailure.h").is_file():
        choices["APIFailureRules"] = ["ReturnError"]
    options = root / "ScanOptions.json"
    options.write_text(
        json.dumps(
            {
                "SchemaVersion": 5,
                "Project": str(project),
                "ConfigRoots": [],
                "InputFiles": [],
                "Inputs": {},
                "FunctionRedirects": [],
                "Options": choices,
            }
        ),
        encoding="utf-8",
    )
    return run(context.tool_command("ModHeaderTool", "scan", project, options))


def declarations(source, directory="Scan"):
    report = json.loads(output_of(scan(source, directory), "MHT scan"))
    require(report["ParametersValidated"], "MHT did not validate the declared options")
    return report["Exports"]
