# Copyright (c) 2026 Nelaric Contributors
"""Run packaged Game behavior through the shared fixture provider and UE Automation."""

import os
import subprocess
from pathlib import Path

from .Automation import check_case
from .BuildEvidence import sha256
from .PackagingInputs import game_executable, packaged_fixture
from .TestContext import TestContext, expect_equal, read_json, require


def expect_packaged(script, mod):
    context = TestContext()
    executable = game_executable(context, "Pak")
    archive = packaged_fixture(context, mod)
    work = Path.cwd().resolve()
    event_trace = work / "events.txt"
    registration_trace = work / "registrations.txt"
    execute_game(
        context,
        script,
        executable,
        {
            "UMF_TEST_MOD_ARCHIVE": str(archive),
            "UMF_TEST_MOD_SHA256": sha256(archive),
            "UMF_TEST_EVENT_TRACE": str(event_trace),
            "UMF_TEST_REGISTRATION_TRACE": str(registration_trace),
        },
    )
    if mod == "ModB":
        rows = [row.split() for row in event_trace.read_text().splitlines()]
        require(len(rows) >= 2 and all(len(row) == 4 for row in rows), f"Incomplete native Event trace: {rows}")
        first, second = rows[0][1], rows[1][1]
        require(first != second, "Two Worlds shared the same ModB session")
        expect_equal(
            rows,
            [
                ["open", first, "0", "0"],
                ["open", second, "0", "0"],
                ["event", first, "1", "11"],
                ["event", second, "1", "22"],
                ["event", first, "2", "33"],
                ["close", first, "2", "33"],
                ["event", second, "2", "44"],
                ["close", second, "2", "44"],
            ],
            "Native ModB deliveries and unsubscription by World",
        )
    elif mod == "ModC":
        expect_equal(
            registration_trace.read_text().splitlines(),
            ["denied", "accepted"],
            "ModC registration results without and with the requested Hook grant",
        )


def execute_game(context, script, executable, env, watch=False, *, automation=None, report_name="Report"):
    module, classification, scripts, *case = (
        Path(script).resolve().relative_to(context.root / "Source").with_suffix("").parts
    )
    require(classification == "Game" and scripts == "TestScripts", f"Invalid packaged test script {script}")
    path = automation or ".".join(("Nelaric", "TestSuite", "Packaged", module, classification, *case))
    work = Path.cwd().resolve()
    report = work / report_name / "index.json"
    home = work / "Home"
    home.mkdir(exist_ok=True)

    options = [
        executable,
        "-Unattended",
        "-NullRHI",
        "-NoShaderCompile",
        "-NoSound",
        "-NoSplash",
        "-NoPause",
        "-stdout",
        "-FullStdOutLogOutput",
        # The pinned Cook stage lists an SDK helper that is absent from the TestSuite Game link.
        "-DisablePlugins=UnitTestsModSDK",
        f"-ini:GameMod:[ModLoader]:bPrepareWorldAtStartup=False,[ModLoader]:bLoadAtStartup={watch},[ModLoader]:bWatchForChanges={watch}",
        "-SaveToUserDir",
        f"-ExecCmds=Automation RunTests {path},Automation SoftQuit",
        f"-ReportExportPath={report.parent}",
        f"-UserDir={work / 'User'}",
        f"-abslog={work / 'Game.log'}",
    ]
    with (work / "Process.log").open("wb") as stream:
        result = subprocess.run(
            options,
            cwd=executable.parent,
            env={**os.environ, "HOME": str(home), "CFFIXED_USER_HOME": str(home), **env},
            stdout=stream,
            stderr=subprocess.STDOUT,
        )
    if not report.is_file():
        log = work / "Game.log" if (work / "Game.log").is_file() else work / "Process.log"
        raise AssertionError(
            f"Game exited with {result.returncode} without a report for {path}\n"
            f"{log.read_text(encoding='utf-8', errors='replace')[-6000:]}"
        )
    check_case(path, [test for test in read_json(report)["tests"] if test["fullTestPath"] == path])
    expect_equal(result.returncode, 0, f"Game exit code after {path}")
