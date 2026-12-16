# Copyright (c) 2026 Nelaric Contributors
"""Review a fork preflight from main and report CI Result on its exact test merge."""

import json
import os
import subprocess
import sys

from common import APPROVAL_ENVIRONMENT, REPOSITORY, api, candidate_from_event, event, output, require, summary
from quality import validate_live_pr

REPO_API = f"/repos/{REPOSITORY}"
REPO_URL = f"https://github.com/{REPOSITORY}"


def validate_candidate(candidate: dict) -> None:
    """Reject stale merges and runs from another branch, fork or PR before granting access."""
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


def report(candidate: dict, title: str, conclusion: str = "", check_id: str = "") -> int:
    """Create or complete the required check, linking reviewers to this workflow run."""
    url = f"{REPO_URL}/actions/runs/{os.environ['GITHUB_RUN_ID']}"
    description = (
        f"[Open Fork CI]({url}) for [PR #{candidate['pr']}]({REPO_URL}/pull/{candidate['pr']}). "
        f"Test merge [`{candidate['commit']}`]({REPO_URL}/commit/{candidate['commit']})."
    )
    if not conclusion:
        description += f" Select **Review deployments**, **{APPROVAL_ENVIRONMENT}**, then **Approve and deploy**."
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
    summary([f"## {title}", "", description, "", f"Base `{candidate['base']}` · Head `{candidate['head']}`"])
    return check["id"]


def request(candidate: dict) -> None:
    """Require the original quality and native jobs before opening the environment review."""
    validate_candidate(candidate)
    run = event()["workflow_run"]
    jobs = api(f"{REPO_API}/actions/runs/{run['id']}/jobs?per_page=100", os.environ["GH_TOKEN"])["jobs"]
    passed = {job["name"] for job in jobs if job["conclusion"] == "success"}
    required = {"Quality / Quality Result", "Check / Native Tools", "Fork Preflight"}
    if run["conclusion"] != "success" or not required.issubset(passed):
        report(candidate, "Fork preflight failed", "failure")
        raise ValueError("The originating CI run must pass Quality and Native Tools")
    output("pr", candidate["pr"])
    output("check-id", report(candidate, "Waiting for engine approval"))


def approve(candidate: dict) -> None:
    """Require a recorded environment review even if the environment was recreated without protection."""
    path = f"{REPO_API}/actions/runs/{os.environ['GITHUB_RUN_ID']}/approvals"
    reviews = api(path, os.environ["GH_TOKEN"])
    require(
        any(
            review["state"] == "approved" and any(env["name"] == APPROVAL_ENVIRONMENT for env in review["environments"])
            for review in reviews
        ),
        "Missing development CI environment approval",
    )
    # The PR or main may have advanced during the review.
    validate_candidate(candidate)
    output("commit", candidate["commit"])


def publish(candidate: dict) -> None:
    """Fail the original check on rejection, cancellation, build failure or a superseded candidate."""
    check_id = os.environ["CHECK_ID"]
    try:
        require(os.environ["APPROVAL_RESULT"] == "success", "Engine approval did not pass")
        require(os.environ["ENGINE_RESULT"] == "success", "Engine validation did not pass")
        validate_candidate(candidate)
    except (KeyError, OSError, TypeError, ValueError):
        report(candidate, "Fork CI failed or the candidate changed", "failure", check_id)
        raise
    report(candidate, "Fork CI passed", "success", check_id)


def main() -> None:
    """Run one trusted phase without checking out PR code or accepting artifacts from the fork."""
    require(os.environ["GITHUB_EVENT_NAME"] == "workflow_run", "Expected a completed CI workflow")
    {"request": request, "approve": approve, "publish": publish}[sys.argv[1]](candidate_from_event())


if __name__ == "__main__":
    try:
        main()
    except (KeyError, OSError, TypeError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
