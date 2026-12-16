# Copyright (c) 2026 Nelaric Contributors
"""Continue a successful fork preflight from main and report CI Result on its exact test merge."""

import json
import os
import subprocess
import sys

from common import REPOSITORY, api, candidate_from_event, event, output, require, summary
from quality import validate_live_pr

REPO_API = f"/repos/{REPOSITORY}"
REPO_URL = f"https://github.com/{REPOSITORY}"


def validate_candidate(candidate: dict) -> None:
    """Reject stale merges and runs from another branch, fork or PR."""
    run = event()["workflow_run"]
    pr = validate_live_pr(candidate, token=os.environ["GH_TOKEN"])
    head = pr["head"]
    require(
        pr["mergeable"] is True
        and head["repo"]["id"] == run["head_repository"]["id"]
        and head["ref"] == run["head_branch"]
        and (
            head["repo"]["full_name"] != REPOSITORY
            or pr["user"]["login"] == "dependabot[bot]"
            or run["actor"]["login"] == "dependabot[bot]"
        ),
        "Expected a mergeable fork or Dependabot PR matching the originating CI run",
    )


def link_run(head: str, url: str, title: str, state: str) -> None:
    """Show the run on the PR head. Only the merge commit carries the required check."""
    status = {"context": "Engine Checks", "target_url": url, "description": title, "state": state}
    result = subprocess.run(
        ["gh", "api", "--silent", "--method", "POST", f"{REPO_API}/statuses/{head}", "--input", "-"],
        input=json.dumps(status),
        text=True,
    )
    if result.returncode:
        print("::warning::Could not link the engine checks on the PR head. See CI Result on the test merge.")


def report(candidate: dict, title: str, conclusion: str = "", check_id: str = "") -> int:
    """Create or complete the required check and link the PR to this run."""
    url = f"{REPO_URL}/actions/runs/{os.environ['GITHUB_RUN_ID']}"
    description = (
        f"[Open engine checks]({url}) for [PR #{candidate['pr']}]({REPO_URL}/pull/{candidate['pr']}). "
        f"Test merge [`{candidate['commit']}`]({REPO_URL}/commit/{candidate['commit']})."
    )
    data = {
        "name": "CI Result",
        "details_url": url,
        "status": "completed" if conclusion else "in_progress",
        "output": {"title": title, "summary": description},
    }
    if conclusion:
        data["conclusion"] = conclusion
    path = f"{REPO_API}/check-runs"
    if check_id:
        require(check_id.isdecimal(), "Invalid check run ID")
        path += f"/{check_id}"
    else:
        data["head_sha"] = candidate["commit"]
    response = subprocess.run(
        ["gh", "api", "--method", "PATCH" if check_id else "POST", path, "--input", "-"],
        input=json.dumps(data),
        text=True,
        stdout=subprocess.PIPE,
        check=True,
    )
    check = json.loads(response.stdout)
    require(check["head_sha"] == candidate["commit"], "The check targets a different commit")
    link_run(candidate["head"], url, title, conclusion or "pending")
    summary([f"## {title}", "", description, "", f"Base `{candidate['base']}` · Head `{candidate['head']}`"])
    return check["id"]


def resolve(candidate: dict) -> None:
    """Require the original quality and native jobs for the merge passed to the engine builds."""
    validate_candidate(candidate)
    run = event()["workflow_run"]
    jobs = api(f"{REPO_API}/actions/runs/{run['id']}/jobs?per_page=100", os.environ["GH_TOKEN"])["jobs"]
    passed = {job["name"] for job in jobs if job["conclusion"] == "success"}
    required = {"Quality / Quality Result", "Check / Native Tools", "Fork Preflight"}
    if run["conclusion"] != "success" or not required.issubset(passed):
        report(candidate, "Fork preflight failed", "failure")
        raise ValueError("The originating CI run must pass Quality and Native Tools")
    output("commit", candidate["commit"])
    output("check-id", report(candidate, "Running engine checks"))


def publish(candidate: dict) -> None:
    """Fail the original check on cancellation, build failure or a superseded candidate."""
    check_id = os.environ["CHECK_ID"]
    try:
        require(os.environ["ENGINE_RESULT"] == "success", "Engine validation did not pass")
        validate_candidate(candidate)
    except (KeyError, OSError, TypeError, ValueError):
        report(candidate, "Engine checks failed or the candidate changed", "failure", check_id)
        raise
    report(candidate, "Engine checks passed", "success", check_id)


def main() -> None:
    """Run one trusted phase without checking out PR code or accepting artifacts from the fork."""
    require(os.environ["GITHUB_EVENT_NAME"] == "workflow_run", "Expected a completed CI workflow")
    {"resolve": resolve, "publish": publish}[sys.argv[1]](candidate_from_event())


if __name__ == "__main__":
    try:
        main()
    except (KeyError, OSError, TypeError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
