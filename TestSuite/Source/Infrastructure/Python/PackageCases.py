# Copyright (c) 2026 Nelaric Contributors
"""Run packaged behavior scenarios without looking inside the supplied archives."""

from pathlib import Path
import shutil

from .BuildEvidence import sha256
from .Packaged import execute_game
from .PackagingInputs import game_executable, packaged_fixture, stage_dir
from .TestContext import TestContext, require


def candidates(work, packages):
    archives = work / "Candidates"
    archives.mkdir()
    env = {
        "UMF_TEST_CANDIDATES": str(archives),
        "UMF_TEST_CASE_ROOT": str(work),
        "UMF_TEST_LIFECYCLE": str(work / "lifecycle.txt"),
        "UMF_TEST_EVENT_TRACE": str(work / "events.txt"),
        "UMF_TEST_PATCH_TRACE": str(work / "patches.txt"),
    }
    for name, path in packages.items():
        dest = archives / (name + ".mod")
        shutil.copy2(path, dest)
        env["UMF_TEST_HASH_" + name.upper()] = sha256(dest)
    return archives, env


def expect_scenario(script, mods):
    ctx = TestContext()
    exe = game_executable(ctx, "Pak")
    work = Path.cwd().resolve()
    case = Path(script).stem
    _, env = candidates(work, {mod: packaged_fixture(ctx, mod) for mod in mods})
    watch = case in {"ModBeforeUnload", "ModUnload", "PackageUnloadWithReference"}
    if watch and ctx.platform != "Mac":
        # The packaged watcher uses the private Game stage on Windows and Linux.
        stage = stage_dir(ctx, "Pak")
        private = work / "WatchStage"
        shutil.copytree(stage, private, symlinks=True, ignore=shutil.ignore_patterns("Mods", "Saved"))
        exe = private / exe.relative_to(stage)
        (exe.parent / "Mods").mkdir()
        env["UMF_TEST_WATCH"] = str(exe.parent / "Mods")
    execute_game(ctx, script, exe, env, watch=watch)
    if case in {"ModEventSubscription", "ModIsolation"}:
        rows = [x.split() for x in (work / "events.txt").read_text().splitlines()]
        events = [r for r in rows if r[0] == "event"]
        if case == "ModEventSubscription":
            require(len(events) == 1 and events[0][2:] == ["1", "31"], f"Unexpected subscriber trace {rows}")
        else:
            require(
                len(events) == 3
                and events[0][1] != events[1][1]
                and events[1][1] == events[2][1]
                and [r[2:] for r in events] == [["1", "11"], ["1", "22"], ["2", "44"]],
                f"World isolation trace {rows}",
            )
        require(
            sum(r[0] == "close" for r in rows) == (2 if case == "ModIsolation" else 1), f"Unreleased sessions {rows}"
        )
