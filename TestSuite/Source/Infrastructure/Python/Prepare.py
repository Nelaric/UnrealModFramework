# Copyright (c) 2026 Nelaric Contributors
"""Prepare shared build inputs and UE reports outside each Python case's time limit."""

import os

from Source.Infrastructure.Python.Automation import run_automation
from Source.Infrastructure.Python.PackagingInputs import prepare_author, prepare_mod, stage_game
from Source.Infrastructure.Python.TestContext import TestContext


if __name__ == "__main__":
    context = TestContext()
    stage = os.environ["_UMF_PREPARATION"]
    if stage == "HostSources":
        context.stage_host(context.run_dir / "Host")
    elif stage == "HostBuild":
        context.build_host()
    elif stage == "RuntimeAutomation":
        context.require_base_build(context.root)
        run_automation(context, context.project, "Runtime")
    elif stage == "HostAutomation":
        run_automation(context, context.built_host() / context.project.name, "Host",
                       {**os.environ, "UMF_TEST_ACTIVE_MODULES": str(context.run_dir / "Automation-Host/ActiveModules.txt")})
    elif stage == "PackagedGame":
        stage_game(context, "Pak")
    elif stage == "IoStoreGame":
        stage_game(context, "IoStore")
    elif stage == "ArchiveGame":
        from Source.Infrastructure.Python.PackagingArchiveCases import prepare_archive_game
        prepare_archive_game(context)
    elif stage.startswith("Author-"):
        prepare_author(context, stage.removeprefix("Author-"))
    elif stage.startswith(("ModFixture-", "FreshFixture-")):
        kind, backend, name = stage.split("-", 2)
        prepare_mod(context, backend, name, fresh=kind == "FreshFixture")
    elif stage == "BlueprintHost":
        from Source.Infrastructure.Python.BlueprintCases import prepare_blueprint
        prepare_blueprint(context)
    elif stage == "BlueprintAutomation":
        from Source.Infrastructure.Python.BlueprintCases import run_blueprint
        run_blueprint(context)
    elif stage == "IncrementalHost":
        from Source.Infrastructure.Python.ToolCases import measure_build
        measure_build(context)
    elif stage == "SDKEditor":
        from Source.Infrastructure.Python.ToolCases import prepare_sdk_editor
        prepare_sdk_editor(context)
    else:
        raise ValueError(f"Unknown preparation stage {stage}")
