# Copyright (c) 2026 Nelaric Contributors
"""Run native fixture packages against the current monolithic Game and its cooked Pak release."""

import os
from pathlib import Path
import shutil
import subprocess

from .Automation import check_case
from .BuildEvidence import sha256
from .TestContext import TestContext, expect_equal, not_run, read_json, require


def fixtures(context):
    return context.root / "TestMods/Packages" / context.platform / context.architecture


def stage_game(context):
    release = fixtures(context)
    if not (release / "Stage").is_dir() or not (release / "AssetRegistry.bin").is_file():
        not_run(f"Missing cooked Pak stage or base release AssetRegistry.bin under {release}")
    host = context.built_host()
    _, receipt = context.target_receipt(host)
    launch = receipt["Launch"]
    require(
        launch.startswith("$(ProjectDir)/")
        and any(entry["Type"] == "Executable" and entry["Path"] == launch for entry in receipt["BuildProducts"]),
        "The staged test requires the Game executable from the candidate's project receipt",
    )
    executable = context.product(host, launch)
    stage = context.run_dir / "PackagedGame"
    shutil.copytree(release / "Stage", stage, symlinks=True)
    sidecars = list(stage.rglob("ModRuntimeRelease.json"))
    require(len(sidecars) == 1, f"Expected one staged Game release sidecar, found {sidecars}")
    sidecar = sidecars[0]
    identity = read_json(sidecar)
    expect_equal(identity["backend"], "Pak", "Cooked release backend")
    expect_equal(
        identity["baseRegistrySha256"].lower(), sha256(release / "AssetRegistry.bin"), "Cooked release Asset Registry"
    )
    staged = (sidecar.parent / executable.name).resolve(strict=True)
    require(staged.is_relative_to(stage) and staged.is_file(), f"Invalid staged Game executable: {staged}")
    # The receipt describes a monolithic target. Keep the staged data and run the newly built candidate code.
    shutil.copy2(executable, staged)
    (context.run_dir / "packaged-executable.txt").write_text(str(staged), encoding="utf-8")


def expect_packaged(script, mod):
    context = TestContext()
    context.require_stage("PackagedGame")
    archive = fixtures(context) / "Mods" / f"{mod}.mod"
    if not archive.is_file():
        not_run(f"Missing native test package {archive}")
    executable = Path((context.run_dir / "packaged-executable.txt").read_text(encoding="utf-8"))
    work = Path.cwd()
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


def execute_game(context, script, executable, env, watch=False):
    module, classification, scripts, *case = (
        Path(script).resolve().relative_to(context.root / "Source").with_suffix("").parts
    )
    require(classification == "Game" and scripts == "TestScripts", f"Invalid packaged test script {script}")
    path = ".".join(("Nelaric", "TestSuite", "Packaged", module, classification, *case))
    work = Path.cwd()
    report = work / "Report/index.json"

    options = [
        executable,
        "-Unattended",
        "-NullRHI",
        "-NoSound",
        "-NoSplash",
        "-NoPause",
        "-stdout",
        "-FullStdOutLogOutput",
        f"-ini:Game:[ModLoader]:bPrepareWorldAtStartup=False,[ModLoader]:bLoadAtStartup={watch},[ModLoader]:bWatchForChanges={watch}",
        "-SaveToUserDir",
        f"-ExecCmds=Automation RunTests {path}",
        "-TestExit=Automation Test Queue Empty",
        f"-ReportExportPath={report.parent}",
        f"-UserDir={work / 'User'}",
        f"-abslog={work / 'Game.log'}",
    ]
    with (work / "Process.log").open("wb") as stream:
        result = subprocess.run(
            options, cwd=executable.parent, env={**os.environ, **env}, stdout=stream, stderr=subprocess.STDOUT
        )
    if not report.is_file():
        log = work / "Game.log" if (work / "Game.log").is_file() else work / "Process.log"
        raise AssertionError(
            f"Game exited with {result.returncode} without a report for {path}\n"
            f"{log.read_text(encoding='utf-8', errors='replace')[-6000:]}"
        )
    check_case(path, [test for test in read_json(report)["tests"] if test["fullTestPath"] == path])
    expect_equal(result.returncode, 0, f"Game exit code after {path}")
