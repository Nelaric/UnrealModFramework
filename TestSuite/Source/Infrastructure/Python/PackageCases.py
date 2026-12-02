# Copyright (c) 2026 Nelaric Contributors
"""Exercise a cooked package or a bounded mutation of a real match for the selected release."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import struct

from .BuildEvidence import sha256
from .Packaged import execute_game, fixtures
from .TestContext import TestContext, not_run, require

MUTATIONS = {
    "InvalidArchiveHeader",
    "TruncatedArchive",
    "InvalidManifest",
    "InvalidIndex",
    "InvalidPayloadDigest",
    "UnsupportedArchiveVersion",
    "IncompatibleEngine",
    "IncompatiblePlatform",
    "IncompatibleArchitecture",
    "IncompatibleContract",
    "InvalidCookReceipt",
    "InvalidPackageRoot",
}


def compact(value):
    return json.dumps(value, separators=(",", ":"), ensure_ascii=False).encode()


def change_archive(source, dest, case):
    with source.open("rb") as src, dest.open("wb") as out:
        header = bytearray(src.read(64))
        require(header[:8] == b"UMFMOD\0\0", "Need a formal UMFMOD fixture")
        msize, idx, isize, size = struct.unpack_from("<4Q", header, 24)
        require(
            size == source.stat().st_size and msize <= 2**20 and isize <= 64 * 2**20 and idx + isize == size,
            "Invalid positive control bounds",
        )
        if case in {"InvalidArchiveHeader", "TruncatedArchive", "UnsupportedArchiveVersion"}:
            if case == "InvalidArchiveHeader":
                header[1] ^= 1
            elif case == "UnsupportedArchiveVersion":
                header[8] = 8
            out.write(header)
            if case != "TruncatedArchive":
                shutil.copyfileobj(src, out, 1024 * 1024)
            return
        manifest = json.loads(src.read(msize))
        src.seek(idx)
        index = json.loads(src.read(isize))
        entries = index["entries"]
        if case == "InvalidManifest":
            manifest["modId"] = ""
        elif case == "InvalidPackageRoot":
            manifest["packageRoot"] = "/DifferentPlugin/"
        elif case == "IncompatibleContract":
            ref = manifest["extensions"]["contracts"][0]
            ref["signature"] = ("1" if ref["signature"][0] != "1" else "2") + ref["signature"][1:]
        elif case.startswith("Incompatible"):
            key = {
                "IncompatibleEngine": "engineVersion",
                "IncompatiblePlatform": "targetPlatform",
                "IncompatibleArchitecture": "targetArchitecture",
            }[case]
            manifest["cookProfile"][key] = "different"
        mbytes = compact(manifest)
        out.write(header)
        out.write(mbytes)
        touched = False
        for entry in entries:
            offset, length = entry["offset"], entry["size"]
            entry["offset"] = out.tell()
            src.seek(offset)
            if entry["path"] == "Metadata/CookReceipt.json" and case == "InvalidCookReceipt":
                require(length <= 2**20, "Unexpectedly large cook receipt")
                receipt = json.loads(src.read(length))
                receipt["format"] = "TestSuite.InvalidReceipt"
                payload = compact(receipt)
                entry.update(size=len(payload), sha256=hashlib.sha256(payload).hexdigest())
                out.write(payload)
                touched = True
            else:
                while length:
                    chunk = src.read(min(length, 1024 * 1024))
                    require(chunk, "Incomplete positive fixture payload")
                    if case == "InvalidPayloadDigest" and not touched and entry["path"].endswith(".pak"):
                        chunk = bytes([chunk[0] ^ 1]) + chunk[1:]
                        touched = True
                    out.write(chunk)
                    length -= len(chunk)
        if case in {"InvalidPayloadDigest", "InvalidCookReceipt"}:
            require(touched, f"Fixture lacks target payload for {case}")
        if case == "InvalidIndex":
            entries[0]["offset"] += 1
        idx = out.tell()
        ibytes = compact(index)
        out.write(ibytes)
        struct.pack_into("<4Q", header, 24, len(mbytes), idx, len(ibytes), out.tell())
        out.seek(0)
        out.write(header)


def expect_scenario(script, mods):
    ctx = TestContext()
    ctx.require_stage("PackagedGame")
    work = Path.cwd()
    case = Path(script).stem
    archives = work / "Candidates"
    archives.mkdir()
    env = {
        "UMF_TEST_CANDIDATES": str(archives),
        "UMF_TEST_CASE_ROOT": str(work),
        "UMF_TEST_LIFECYCLE": str(work / "lifecycle.txt"),
        "UMF_TEST_EVENT_TRACE": str(work / "events.txt"),
        "UMF_TEST_PATCH_TRACE": str(work / "patches.txt"),
    }
    for i, mod in enumerate(mods):
        source = fixtures(ctx) / "Mods" / (mod + ".mod")
        if not source.is_file():
            not_run(f"Missing cooked {mod} package for {case}: {source}")
        dest = archives / (mod + ".mod")
        if case in MUTATIONS:
            change_archive(source, dest, case)
        else:
            shutil.copy2(source, dest)
        if i == 0:
            env.update(UMF_TEST_CONTROL=str(source), UMF_TEST_CONTROL_SHA=sha256(source))
        env["UMF_TEST_HASH_" + mod.upper()] = sha256(dest)
    if case == "ResourceLimit":
        for i in range(128):  # One real archive plus 128 inert files exceeds the 128-candidate boundary.
            (archives / f"entry{i:03}.mod").touch()
    exe = Path((ctx.run_dir / "packaged-executable.txt").read_text(encoding="utf-8"))
    watch = case in {"ModBeforeUnload", "ModUnload", "PackageUnloadWithReference"}
    if watch:
        # Watch only the per-case Game instance's physical startup Mods directory.
        stage = ctx.run_dir / "PackagedGame"
        private = work / "WatchStage"
        shutil.copytree(stage, private, ignore=shutil.ignore_patterns("Mods", "Saved"))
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
