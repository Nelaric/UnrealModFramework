# Copyright (c) 2026 Nelaric Contributors
"""Build one isolated Editor for jobs that need both Runtime and generated Host automation."""

import os
import sys
from pathlib import Path

from build_target import Target, UnrealBuild
from common import require


def main() -> None:
    job = Target()
    require(not job.game and os.environ["CI_SHARED_EDITOR"] == "true", "Expected a shared Editor job")
    suite = job.source / "TestSuite"
    workspace = job.work / "test-run"
    workspace.mkdir()
    sys.path.insert(0, str(suite))
    from Source.Infrastructure.Python.TestContext import TestContext

    # Use the same staging routine and paths as the HostBuild test prerequisite.
    os.environ.update(UMF_TESTSUITE_ROOT=str(suite), UMF_TEST_TARGET="Editor", _UMF_TEST_RUN=str(workspace))
    context = TestContext()
    project = context.stage_host(workspace / "Host")
    editor = UnrealBuild(job, project, job.host.platform, job.host.arch, "Editor")
    if job.host.platform == "Linux":
        # The authoring test uses private BlueprintIntegration types. Compile it
        # into this CI host only, before the independent saved-asset build.
        from Source.Infrastructure.Python.BlueprintCases import link_authoring_fixture

        fixture = link_authoring_fixture(context, context.plugin)
        try:
            editor.build()
        finally:
            fixture.unlink()
    else:
        editor.build()
    editor.verify()
    with Path(os.environ["GITHUB_ENV"]).open("a", encoding="utf-8") as stream:
        stream.write(f"UMF_TEST_EDITOR_WORKSPACE={workspace}\n")


if __name__ == "__main__":
    main()
