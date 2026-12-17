# Copyright (c) 2026 Nelaric Contributors
"""Prepare the pinned build and aggregate native, Editor and Game results."""

from __future__ import annotations

import json
import os
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

from build_matrix import EDITOR_JOBS, EDITORS, GAME_PROBES, GAMES
from common import (
    ENGINE_CONFIGURATION,
    ENGINE_VERSION,
    REPOSITORY,
    api,
    candidate_from_event,
    engine_release_tag,
    event,
    is_digest,
    json_object,
    output,
    require,
    summary,
    verify_checkout,
)

JOBS = {"prepare": "Prepare", "native-tools": "Native Tools"}
JOBS.update({job: name for job, (_, name) in EDITOR_JOBS.items()})
JOBS.update({f"game-{key}": f"Game / {target.label}" for key, target in GAMES.items()})


def engine_run() -> bool:
    """Run the full matrix for each admitted main PR and for manual main builds."""
    payload = event()
    if payload["repository"]["full_name"] != REPOSITORY or os.environ["GITHUB_REPOSITORY"] != REPOSITORY:
        return False
    if os.environ["GITHUB_EVENT_NAME"] == "workflow_dispatch":
        ref = os.environ["GITHUB_REF"]
        caller = os.environ["GITHUB_WORKFLOW_REF"]
        return ref == "refs/heads/main" and caller in {
            f"{REPOSITORY}/.github/workflows/ci.yml@{ref}",
            f"{REPOSITORY}/.github/workflows/cd.yml@{ref}",
        }
    return os.environ["GITHUB_EVENT_NAME"] == "pull_request" and payload["pull_request"]["base"]["ref"] == "main"


def prepare() -> None:
    """Resolve the caller commit without relying on a preceding Quality run."""
    candidate = candidate_from_event()
    verify_checkout(Path("source"), candidate)
    require(engine_run(), "Expected a main PR or a manual main build")
    print(f"UE {ENGINE_VERSION}, UMFCI {engine_release_tag()}, commit {candidate['commit']}")
    output("identity", json.dumps(candidate, separators=(",", ":")))
    output("commit", candidate["commit"])


def timestamp(value):
    return datetime.fromisoformat(value.replace("Z", "+00:00"))


def job_durations(token, current_job):
    repo = os.environ["GITHUB_REPOSITORY"]
    run_id = os.environ["GITHUB_RUN_ID"]
    latest = {}
    for page in range(1, 12):
        jobs = api(f"/repos/{repo}/actions/runs/{run_id}/jobs?filter=all&per_page=100&page={page}", token)["jobs"]
        for job in jobs:
            # Reusable workflow job names include the caller, e.g. Check / Editor / Linux x86_64.
            name = job["name"].removeprefix("Check / ")
            if name not in latest or job["id"] > latest[name]["id"]:
                latest[name] = job
        if len(jobs) < 100:
            break
    durations = {
        name: (timestamp(job["completed_at"]) - timestamp(job["started_at"])).total_seconds()
        for name, job in latest.items()
        if job["started_at"] and job["completed_at"]
    }
    result_start = latest.get(current_job, {}).get("started_at")
    return durations, timestamp(result_start) if result_start else None


def report_ci_budget(token: str) -> None:
    """Time the longest dependency path through CI, excluding runner queues and duplicate attempts."""
    durations, started = job_durations(token, "CI Result")
    resolve = "Quality / Resolve Candidate"
    quality_result = "Quality / Quality Result"
    parallel = [
        seconds
        for name, seconds in durations.items()
        if name.startswith("Quality / ") and name not in {resolve, quality_result}
    ]
    require(started and parallel, "Missing CI or Quality timestamps")
    quality = durations[resolve] + max(parallel) + durations[quality_result]
    worker = max((name for name in JOBS.values() if name != "Prepare"), key=lambda name: durations.get(name, 0))
    finish = (datetime.now(timezone.utc) - started).total_seconds()
    elapsed = quality + durations["Prepare"] + durations[worker] + durations["Check Result"] + finish
    seconds = round(elapsed)
    status = "within budget" if elapsed < 1200 else "over budget"
    lines = [
        "### CI critical path excluding runner queues",
        "",
        f"**{seconds // 60}m {seconds % 60:02d}s** through the final gate ({status}, target under 20m).",
        "",
        f"Longest parallel job is {worker} at {durations[worker]:.0f}s (target 1050s).",
    ]
    print("\n".join(lines))
    summary(lines)


def planned_count(cases: list[str]) -> int:
    """Reject missing, empty and duplicate Editor manifests before accepting a job report."""
    require(isinstance(cases, list) and cases and all(isinstance(case, str) for case in cases), "Invalid case list")
    require(len(set(cases)) == len(cases), "Duplicate case in an Editor job")
    return len(cases)


def checked_counts(counts, total):
    require(type(total) is int and total >= 0, "Missing or invalid planned test count")
    require(
        isinstance(counts, dict) and type(counts.get("total")) is int and counts["total"] == total,
        "Reported test total differs from discovery",
    )
    values = tuple(counts.get(key) for key in ("passed", "failed", "not_run", "cancelled"))
    require(
        all(type(n) is int and n >= 0 for n in values) and sum(values) == total,
        "Incomplete or inconsistent test counts",
    )
    return values


def report_tests():
    require(os.environ["CI_TARGET"].endswith("-editor"), "Only Editor jobs run TestSuite")
    kind = "Editor"
    try:
        total = planned_count(json.loads(os.environ["CI_EDITOR_CASES"]))
    except (KeyError, TypeError, ValueError) as error:
        message = f"{kind} TestSuite: Total: ?, Passed: ?, Errors: ? (test discovery unavailable)"
        print(f"{message}: {error}", file=sys.stderr)
        summary([message])
        return 1
    path = Path(os.environ["RUNNER_TEMP"]) / "umf-test-counts.json"
    counts = {"total": total, "passed": 0, "failed": 0, "not_run": total, "cancelled": 0}
    complete = False
    try:
        reported = json_object(path)
        counts["passed"], counts["failed"], counts["not_run"], counts["cancelled"] = checked_counts(reported, total)
        complete = True
    except (KeyError, ValueError, OSError) as error:
        print(f"No valid test report for {kind}: {error}", file=sys.stderr)
    output("tests", json.dumps(counts))
    errors = counts["failed"] + counts["not_run"]
    message = (
        f"{kind} TestSuite: Total: {total}, Passed: {counts['passed']}, Errors: {errors} "
        f"(Failed: {counts['failed']}, Not run: {counts['not_run']}), Cancelled: {counts['cancelled']}"
    )
    print(message)
    summary([message])
    return int(not complete or errors != 0 or counts["cancelled"] != 0)


def test_summary(needs, issues, editor_jobs):
    lines = [
        "",
        "### Editor TestSuite",
        "",
        "| Target | Total | Passed | Errors | Failed | Not run | Cancelled |",
        "| --- | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    try:
        plan = json.loads(needs["prepare"]["outputs"]["test-plan"])
    except (KeyError, ValueError, TypeError):
        plan = {}
    totals = [0] * 6
    known = True
    for job in editor_jobs:
        name = JOBS[job]
        try:
            total = planned_count(plan[job])
        except (KeyError, TypeError, ValueError):
            known = False
            issues.append(f"{name}: planned test count unavailable")
            lines.append(f"| {name} | ? | ? | ? | ? | ? | ? |")
            continue
        try:
            counts = json.loads(needs[job]["outputs"]["tests"])
            passed, failed, not_run, cancelled = checked_counts(counts, total)
        except (KeyError, ValueError, TypeError):
            passed, failed, not_run, cancelled = 0, 0, total, 0
            issues.append(f"{name}: valid test results unavailable")
        errors = failed + not_run
        if errors:
            issues.append(f"{name}: {failed} failed, {not_run} not run")
        if cancelled:
            issues.append(f"{name}: {cancelled} planned cases cancelled")
        row = [total, passed, errors, failed, not_run, cancelled]
        totals = [left + right for left, right in zip(totals, row)]
        lines.append(f"| {name} | " + " | ".join(map(str, row)) + " |")
    label = "All targets" if known else "Targets with known totals"
    lines.append(f"| **{label}** | " + " | ".join(map(str, totals)) + " |")
    if not known:
        lines.append("| **All targets** | ? | ? | ? | ? | ? | ? |")
    return lines


def game_summary(needs, candidate, issues):
    """Track unsigned iOS artifacts independently of runtime Mod loading."""
    lines = [
        "",
        "### Game validation",
        "",
        "| Target | Cook | Runtime | Build + Cook | Mod load | Assigned cases |",
        "| --- | --- | --- | --- | --- | --- |",
    ]
    for key, game in GAMES.items():
        job = f"game-{key}"
        build_only = game.runtime is None
        cases = () if build_only else GAME_PROBES[game.platform][1]
        try:
            evidence = json.loads(needs[job]["outputs"]["ios-build" if build_only else "mod-load"])
            valid = (
                needs[job]["result"] == "success"
                and isinstance(evidence, dict)
                and evidence.get("commit") == candidate["commit"]
                and evidence.get("run") == os.environ["GITHUB_RUN_ID"]
                and evidence.get("target") == game.cook_target
                and evidence.get("cook") == game.cook
            )
            if valid and build_only:
                hashes = evidence.get("sha256")
                valid = (
                    evidence.get("unsigned") is True
                    and evidence.get("configuration") == ENGINE_CONFIGURATION
                    and isinstance(hashes, dict)
                    and all(is_digest(hashes.get(k)) for k in ("linked", "executable", "entryMap", "assetRegistry"))
                )
            elif valid:
                valid = (
                    evidence.get("runtime") == game.runtime
                    and evidence.get("loaded") is True
                    and evidence.get("cases") == list(cases)
                    and is_digest(evidence.get("wasm"))
                    and is_digest(evidence.get("mixed"))
                    and evidence["wasm"] != evidence["mixed"]
                )
        except (KeyError, TypeError, ValueError):
            valid = False
        if not valid:
            report = "unsigned iOS build" if build_only else "Mod load"
            issues.append(f"{JOBS[job]}: missing or invalid {report} report")
        status = "passed" if valid else "unconfirmed"
        runtime = game.runtime or "unsigned build only"
        load = "not run" if build_only else status
        lines.append(f"| {game.label} | {game.cook} | {runtime} | {status} | {load} | {', '.join(cases) or '—'} |")
    return lines


def aggregate():
    started = time.monotonic()
    needs = json.loads(os.environ["NEEDS_JSON"])
    candidate = json.loads(os.environ.get("CI_IDENTITY") or "{}")
    lines = [
        "## Check Result",
        "",
        f"- Candidate Commit `{candidate.get('commit') or 'Unavailable'}`",
        f"- Engine Version `{ENGINE_VERSION}`",
        f"- UMFCI Release `{os.environ.get('UMFCI_RELEASE_TAG', 'Unavailable')}`",
    ]
    lines.extend(["", "| Job | Result | Job Duration (s) |", "| --- | --- | ---: |"])
    issues = []
    split = needs["prepare"]["outputs"].get("split-editors")
    require(split in {"true", "false"}, "Missing Editor job layout")
    editor_jobs = list(EDITOR_JOBS) if split == "true" else [f"editor-{key}" for key in EDITORS]
    jobs = [job for job in JOBS if job not in EDITOR_JOBS or job in editor_jobs]
    try:
        durations, result_start = job_durations(os.environ["ACTIONS_READ_TOKEN"], "Check Result")
    except (OSError, KeyError, ValueError) as error:
        durations, result_start = {}, None
        print(f"Could not read job durations: {error}", file=sys.stderr)
    for job in jobs:
        name = JOBS[job]
        state = needs.get(job, {}).get("result", "missing")
        if state != "success":
            issues.append(f"{name}: {state}")
        duration = f"{durations[name]:.2f}" if name in durations else "Unavailable"
        lines.append(f"| {name} | {state} | {duration} |")
    tests = test_summary(needs, issues, editor_jobs) + game_summary(needs, candidate, issues)
    if not engine_run():
        issues.append("Authorized engine validation is required for this candidate")
    if candidate != candidate_from_event():
        issues.append("The build identity differs from the caller commit")

    elapsed = time.monotonic() - started
    if result_start is not None:
        elapsed = max(elapsed, (datetime.now(timezone.utc) - result_start).total_seconds())
    result = "Failure" if issues else "Success"
    lines.extend([f"| Check Result | {result.lower()} | {elapsed:.2f} |", ""])
    passed_jobs = sum(needs.get(job, {}).get("result") == "success" for job in jobs)
    job_counts = f"Upstream jobs: Total: {len(jobs)}, Passed: {passed_jobs}, Errors: {len(jobs) - passed_jobs}"
    lines.append(job_counts)
    lines.extend(tests)
    print("\n".join([job_counts, *tests]))
    if all(JOBS[job] in durations for job in jobs):
        parallel_duration = max(durations[JOBS[job]] for job in jobs if job != "prepare")
        total = durations["Prepare"] + parallel_duration + elapsed
        lines.extend([f"**Check phase excluding queue time** {total:.2f} seconds", ""])
    lines.extend(f"- {issue.replace(chr(10), ' ')}" for issue in issues)
    lines.extend(["", f"**Overall Result** {result}"])
    summary(lines)
    for issue in issues:
        print(issue, file=sys.stderr)
    return int(bool(issues))


def main():
    actions = {
        "prepare": prepare,
        "verify": lambda: verify_checkout(Path("source"), json.loads(os.environ["CI_IDENTITY"])),
        "aggregate": aggregate,
        "report-tests": report_tests,
    }
    return actions[sys.argv[1]]()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (KeyError, ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
