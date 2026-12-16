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

from build_matrix import EDITORS, GAMES
from common import (
    CHECK_WORKFLOW,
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

JOBS = {"prepare": "Prepare"}
if os.environ.get("GITHUB_EVENT_NAME") != "workflow_run":
    JOBS["native-tools"] = "Native Tools"
JOBS.update({f"editor-{key}": f"Editor / {GAMES[key].label}" for key in EDITORS})
JOBS.update({f"game-{key}": f"Game / {target.label}" for key, target in GAMES.items()})


def engine_run() -> bool:
    """Allow internal PRs, manual main builds and the trusted workflow after a successful fork preflight."""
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
    if os.environ["GITHUB_EVENT_NAME"] == "workflow_run":
        run = payload["workflow_run"]
        return os.environ["GITHUB_WORKFLOW_REF"] == CHECK_WORKFLOW and run["conclusion"] == "success"
    if os.environ["GITHUB_EVENT_NAME"] != "pull_request":
        return False
    pr = payload["pull_request"]
    head_repository = pr["head"]["repo"] or {}
    return (
        pr["base"]["ref"] == "main"
        and head_repository.get("full_name") == REPOSITORY
        and pr["user"]["login"] != "dependabot[bot]"
        and os.environ.get("GITHUB_ACTOR") != "dependabot[bot]"
    )


def prepare() -> None:
    """Resolve the caller commit without relying on a preceding Quality run."""
    candidate = candidate_from_event()
    verify_checkout(Path("source"), candidate)
    candidate["engine"] = engine_run()
    print(f"UE {ENGINE_VERSION}, UMFCI {engine_release_tag()}, commit {candidate['commit']}")
    output("identity", json.dumps(candidate, separators=(",", ":")))
    output("commit", candidate["commit"])
    output("engine", str(candidate["engine"]).lower())


def timestamp(value):
    return datetime.fromisoformat(value.replace("Z", "+00:00"))


def job_durations(token):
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
    result_start = latest.get("Check Result", {}).get("started_at")
    return durations, timestamp(result_start) if result_start else None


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
        total = json.loads(os.environ["CI_TEST_PLAN"])[kind]
        require(type(total) is int and total >= 0, "Invalid planned test count")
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
    return int(not complete or errors != 0)


def test_summary(needs, issues):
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
    for job, name in JOBS.items():
        kind = job.split("-", 1)[0].title()
        if kind != "Editor":
            continue
        total = plan.get(kind) if isinstance(plan, dict) else None
        if type(total) is not int or total < 0:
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
        "| Target | Cook | Runtime | Build + Cook | Mod load |",
        "| --- | --- | --- | --- | --- |",
    ]
    for key, game in GAMES.items():
        job = f"game-{key}"
        build_only = game.runtime is None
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
        lines.append(f"| {game.label} | {game.cook} | {runtime} | {status} | {load} |")
    return lines


def aggregate():
    started = time.monotonic()
    needs = json.loads(os.environ["NEEDS_JSON"])
    candidate = json.loads(os.environ.get("CI_IDENTITY") or "{}")
    if os.environ["GITHUB_EVENT_NAME"] == "pull_request" and not engine_run():
        for job in ("prepare", "native-tools"):
            require(needs[job]["result"] == "success", f"Fork preflight failed at {job}")
        require(candidate["commit"] == os.environ["GITHUB_SHA"], "Unexpected fork preflight commit")
        summary(["## Fork preflight passed", "", "Engine checks continue automatically in **Check**."])
        return 0
    lines = [
        "## Check Result",
        "",
        f"- Candidate Commit `{candidate.get('commit') or 'Unavailable'}`",
        f"- Engine Version `{ENGINE_VERSION}`",
        f"- UMFCI Release `{os.environ.get('UMFCI_RELEASE_TAG', 'Unavailable')}`",
    ]
    lines.extend(["", "| Job | Result | Job Duration (s) |", "| --- | --- | ---: |"])
    issues = []
    try:
        durations, result_start = job_durations(os.environ["ACTIONS_READ_TOKEN"])
    except (OSError, KeyError, ValueError) as error:
        durations, result_start = {}, None
        print(f"Could not read job durations: {error}", file=sys.stderr)
    for job, name in JOBS.items():
        state = needs.get(job, {}).get("result", "missing")
        if state != "success":
            issues.append(f"{name}: {state}")
        duration = f"{durations[name]:.2f}" if name in durations else "Unavailable"
        lines.append(f"| {name} | {state} | {duration} |")
    tests = test_summary(needs, issues) + game_summary(needs, candidate, issues)
    if not candidate.get("engine") or not engine_run():
        issues.append("Authorized engine validation is required for this candidate")
    if candidate.get("repository") != REPOSITORY or candidate.get("commit") != candidate_from_event()["commit"]:
        issues.append("The build identity differs from the caller commit")

    elapsed = time.monotonic() - started
    if result_start is not None:
        elapsed = max(elapsed, (datetime.now(timezone.utc) - result_start).total_seconds())
    result = "Failure" if issues else "Success"
    lines.extend([f"| Check Result | {result.lower()} | {elapsed:.2f} |", ""])
    passed_jobs = sum(needs.get(job, {}).get("result") == "success" for job in JOBS)
    job_counts = f"Upstream jobs: Total: {len(JOBS)}, Passed: {passed_jobs}, Errors: {len(JOBS) - passed_jobs}"
    lines.append(job_counts)
    lines.extend(tests)
    print("\n".join([job_counts, *tests]))
    if all(name in durations for name in JOBS.values()):
        parallel_duration = max(durations[name] for job, name in JOBS.items() if job != "prepare")
        total = durations["Prepare"] + parallel_duration + elapsed
        lines.extend([f"**Critical Path Excluding Queue Time** {total:.2f} seconds", ""])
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
