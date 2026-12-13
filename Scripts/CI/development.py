# Copyright (c) 2026 Nelaric Contributors
"""Resolve the GitHub candidate and enforce the Development CI result."""

from __future__ import annotations

import hashlib
import json
import os
import re
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path
from urllib.request import Request, urlopen

if __package__:
    from .build_matrix import EDITORS, GAMES
else:
    from build_matrix import EDITORS, GAMES

CONTROL = Path(__file__).resolve().parents[2]
REPOSITORY = "Nelaric/UnrealModFramework"
UMFCI_REPOSITORY = "Nelaric/UMFCI"
APPROVAL_TASK = "umf-development-ci"
APPROVAL_ENVIRONMENT = "development-ci-approval"
MAINTAINER_ROLES = {"admin", "maintain"}
ENGINE_VERSION = "5.6.1"
ENGINE_CONFIGURATION = "Development"
JOBS = {"code-quality": "Code Quality", "native-tools": "Native Tools"}
JOBS.update({f"editor-{key}": f"Editor / {GAMES[key].label}" for key in EDITORS})
JOBS.update({f"game-{key}": f"Game / {target.label}" for key, target in GAMES.items()})


def require(condition, message):
    if not condition:
        raise ValueError(message)


def json_object(path):
    with Path(path).open(encoding="utf-8-sig") as stream:
        value = json.load(stream)
    require(isinstance(value, dict), f"{path}: expected a JSON object")
    return value


def write_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, sort_keys=True) + "\n", encoding="utf-8")


def sha256(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def is_digest(value, length=64):
    return isinstance(value, str) and re.fullmatch(rf"[0-9a-f]{{{length}}}", value) is not None


def output(name, value):
    with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as stream:
        stream.write(f"{name}={value}\n")


def summary(lines):
    with Path(os.environ["GITHUB_STEP_SUMMARY"]).open("a", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")


def open_api(path, token="", *, accept="application/vnd.github+json", timeout=30):
    headers = {
        "Accept": accept,
        "User-Agent": "umf-development-ci",
        "X-GitHub-Api-Version": "2022-11-28",
    }
    request = Request(os.environ["GITHUB_API_URL"] + path, headers=headers)
    if token:
        request.add_unredirected_header("Authorization", f"Bearer {token}")
    return urlopen(request, timeout=timeout)


def api(path, token=""):
    with open_api(path, token) as response:
        return json.load(response)


def event():
    return json_object(os.environ["GITHUB_EVENT_PATH"])


def deployment_approval(payload):
    record = payload["deployment"]
    require(
        payload["repository"]["full_name"] == REPOSITORY
        and record["task"] == APPROVAL_TASK
        and record["environment"] == APPROVAL_ENVIRONMENT,
        "Expected a Development CI validation request",
    )
    commit = os.environ["GITHUB_SHA"]
    require(
        is_digest(commit, 40) and record["ref"] == record["sha"] == commit,
        "The approval must target the exact reviewed test merge SHA",
    )
    creator = record["creator"]
    require(
        creator["type"] == "User" and creator["id"] == payload["sender"]["id"], "A maintainer must submit the approval"
    )
    approval = record["payload"]
    number = approval.get("pull_request") if isinstance(approval, dict) else None
    require(
        type(number) is int and number > 0 and all(is_digest(approval.get(key), 40) for key in ("head", "base")),
        "Invalid fork PR approval",
    )
    return approval


def event_pr_number(payload):
    name = os.environ["GITHUB_EVENT_NAME"]
    if name == "deployment":
        return deployment_approval(payload)["pull_request"]
    if name != "pull_request":
        return 0
    number = payload["number"]
    require(
        type(number) is int and number > 0 and os.environ["GITHUB_REF"] == f"refs/pull/{number}/merge",
        "Expected a PR test merge ref",
    )
    return number


def engine_run(payload=None):
    payload = event() if payload is None else payload
    if payload["repository"]["full_name"] != REPOSITORY or not event_pr_number(payload):
        return False
    if os.environ["GITHUB_EVENT_NAME"] == "deployment":
        return True
    pr = payload["pull_request"]
    head_repository = pr["head"]["repo"] or {}
    return (
        pr["base"]["ref"] == "main"
        and head_repository.get("full_name") == REPOSITORY
        and pr["user"]["login"] != "dependabot[bot]"
        and os.environ.get("GITHUB_ACTOR") != "dependabot[bot]"
    )


def validate_live_pr(candidate, *, allow_closed=False):
    """Bind the result to the PR head and, while open, its live test merge."""
    repo = candidate["repository"]
    token = os.environ.get("PUBLIC_READ_TOKEN", "")
    pr = api(f"/repos/{repo}/pulls/{candidate['pr']}", token)
    require(
        pr["base"]["ref"] == "main"
        and pr["base"]["repo"]["full_name"] == repo
        and pr["head"]["sha"] == candidate["head"],
        "The PR head or target branch has changed",
    )
    if allow_closed and pr["state"] == "closed":
        # A completed candidate can finish reporting after its PR closes.
        # Checkout verification already bound the candidate to both parents.
        return
    require(pr["state"] == "open", "The PR is no longer open")
    require(pr["base"]["sha"] == candidate["base"], "The PR main base has changed")
    require(pr["merge_commit_sha"] == candidate["commit"], "The PR test merge commit has changed")
    base = api(f"/repos/{repo}/git/ref/heads/main", token)
    require(base["object"]["sha"] == candidate["base"], "Main has moved since the candidate was selected")


def validate_approval_author(payload):
    creator = payload["deployment"]["creator"]["login"]
    require(
        isinstance(creator, str) and re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9-]{0,38}", creator),
        "Invalid GitHub approval author",
    )
    token = os.environ.get("PUBLIC_READ_TOKEN", "")
    permission = api(f"/repos/{REPOSITORY}/collaborators/{creator}/permission", token)
    require(permission["role_name"] in MAINTAINER_ROLES, "The fork PR approval requires repository maintain access")


def resolve_candidate():
    payload = event()
    repo = os.environ["GITHUB_REPOSITORY"]
    commit = os.environ["GITHUB_SHA"]
    require(is_digest(commit, 40), "Expected an exact candidate commit SHA")
    number = event_pr_number(payload)
    candidate = {
        "repository": repo,
        "commit": commit,
        "pr": number,
        "base": "",
        "head": "",
        "engine": engine_run(payload),
    }
    if os.environ["GITHUB_EVENT_NAME"] == "deployment":
        approval = deployment_approval(payload)
        validate_approval_author(payload)
        candidate.update(base=approval["base"], head=approval["head"])
    elif number:
        pr = payload["pull_request"]
        candidate.update(base=pr["base"]["sha"], head=pr["head"]["sha"])
    if number:
        require(is_digest(candidate["head"], 40) and is_digest(candidate["base"], 40), "Invalid PR head or base SHA")
        validate_live_pr(candidate)
    output("source", candidate["repository"])
    output("commit", candidate["commit"])
    output("identity", json.dumps(candidate, separators=(",", ":")))
    output("pr", candidate["pr"])
    output("engine", str(candidate["engine"]).lower())


def verify_checkout(source, candidate):
    """Verify the selected commit and the base/head order of a PR test merge."""

    def git(*args):
        return subprocess.check_output(["git", "-C", str(source), *args], text=True).strip()

    require(git("rev-parse", "HEAD") == candidate["commit"], "The checkout differs from the selected candidate")
    if candidate["pr"]:
        parents = git("show", "-s", "--format=%P", "HEAD").split()
        require(
            parents == [candidate["base"], candidate["head"]], "PR merge parents differ from the selected base and head"
        )


def engine_release_tag(variable="UMFCI_RELEASE_TAG"):
    tag = os.environ.get(variable, "")
    require(
        re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", tag) and tag.lower() != "latest",
        f"Set {variable} to an explicit UMFCI release tag",
    )
    return tag


def timestamp(value):
    return datetime.fromisoformat(value.replace("Z", "+00:00"))


def job_durations(token):
    repo = os.environ["GITHUB_REPOSITORY"]
    run_id = os.environ["GITHUB_RUN_ID"]
    latest = {}
    for page in range(1, 12):
        jobs = api(f"/repos/{repo}/actions/runs/{run_id}/jobs?filter=all&per_page=100&page={page}", token)["jobs"]
        for job in jobs:
            if job["name"] not in latest or job["id"] > latest[job["name"]]["id"]:
                latest[job["name"]] = job
        if len(jobs) < 100:
            break
    durations = {
        name: (timestamp(job["completed_at"]) - timestamp(job["started_at"])).total_seconds()
        for name, job in latest.items()
        if job["started_at"] and job["completed_at"]
    }
    result_start = latest.get("Development Result", {}).get("started_at")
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
        plan = json.loads(needs["code-quality"]["outputs"]["test-plan"])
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
    lines = [
        "## Development Result",
        "",
        f"- Candidate Commit `{candidate.get('commit') or 'Unavailable'}`",
        f"- PR Head `{candidate.get('head') or 'Unavailable'}`",
        f"- Base Commit `{candidate.get('base') or 'Unavailable'}`",
        f"- Engine Version `{ENGINE_VERSION}`",
        f"- UMFCI Release `{os.environ.get('UMFCI_RELEASE_TAG', 'Unavailable')}`",
        f"- iOS Engine Release `{os.environ.get('UMFCI_IOS_RELEASE_TAG', 'Unavailable')}`",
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
    if not candidate.get("engine"):
        issues.append("Authorized engine validation is required for this candidate")
    if not issues:
        try:
            verify_current_candidate(candidate)
        except (KeyError, OSError, ValueError) as error:
            issues.append(f"Candidate is stale or unverifiable ({error})")

    elapsed = time.monotonic() - started
    if result_start is not None:
        elapsed = max(elapsed, (datetime.now(timezone.utc) - result_start).total_seconds())
    result = "Failure" if issues else "Success"
    lines.extend([f"| Development Result | {result.lower()} | {elapsed:.2f} |", ""])
    passed_jobs = sum(needs.get(job, {}).get("result") == "success" for job in JOBS)
    job_counts = f"Upstream jobs: Total: {len(JOBS)}, Passed: {passed_jobs}, Errors: {len(JOBS) - passed_jobs}"
    lines.append(job_counts)
    lines.extend(tests)
    print("\n".join([job_counts, *tests]))
    if all(name in durations for name in JOBS.values()):
        parallel_duration = max(durations[name] for job, name in JOBS.items() if job != "code-quality")
        total = durations["Code Quality"] + parallel_duration + elapsed
        lines.extend([f"**Critical Path Excluding Queue Time** {total:.2f} seconds", ""])
    lines.extend(f"- {issue.replace(chr(10), ' ')}" for issue in issues)
    lines.extend(["", f"**Overall Result** {result}"])
    summary(lines)
    for issue in issues:
        print(issue, file=sys.stderr)
    return int(bool(issues))


def verify_current_candidate(candidate):
    payload = event()
    require(engine_run(payload), "A Development result requires an engine build")
    require(
        candidate["engine"]
        and candidate["repository"] == REPOSITORY
        and candidate["commit"] == os.environ["GITHUB_SHA"]
        and candidate["pr"] == event_pr_number(payload),
        "The Development result does not match the current PR candidate",
    )
    validate_live_pr(candidate, allow_closed=True)


def main():
    actions = {
        "resolve": resolve_candidate,
        "verify": lambda: verify_checkout(Path("source"), json.loads(os.environ["CI_IDENTITY"])),
        "validate-config": lambda: print(
            f"UMFCI {engine_release_tag()}, iOS {engine_release_tag('UMFCI_IOS_RELEASE_TAG')}"
        ),
        "aggregate": aggregate,
        "report-tests": report_tests,
    }
    return actions[sys.argv[1]]()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (KeyError, ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
