# Copyright (c) 2026 Nelaric Contributors
"""Validate PR identity before quality checks and after the complete CI run."""

import json
import os
import subprocess
import sys
from pathlib import Path

from common import api, candidate_from_event, output, require, verify_checkout


def validate_live_pr(candidate: dict, *, allow_closed: bool = False, token: str = "") -> dict:
    """Bind the result to the PR head and, while open, its live test merge."""
    repo = candidate["repository"]
    token = token or os.environ.get("PUBLIC_READ_TOKEN", "")
    pr = api(f"/repos/{repo}/pulls/{candidate['pr']}", token)
    require(
        pr["base"]["ref"] == candidate["branch"]
        and pr["base"]["repo"]["full_name"] == repo
        and pr["head"]["sha"] == candidate["head"],
        "The PR head or target branch has changed",
    )
    if allow_closed and pr["state"] == "closed":
        # A completed candidate can finish reporting after its PR closes.
        # Checkout verification already bound the candidate to both parents.
        return pr
    require(pr["state"] == "open", "The PR is no longer open")
    require(pr["base"]["sha"] == candidate["base"], "The PR base has changed")
    require(pr["merge_commit_sha"] == candidate["commit"], "The PR test merge commit has changed")
    if candidate["branch"] == "main":
        base = api(f"/repos/{repo}/git/ref/heads/main", token)
        require(base["object"]["sha"] == candidate["base"], "Main has moved since the candidate was selected")
    return pr


def resolve() -> None:
    """Record the exact source inspected by Quality after verifying the checkout and PR."""
    candidate = candidate_from_event()
    verify_checkout(Path("source"), candidate)
    if candidate["pr"]:
        validate_live_pr(candidate)
    output("identity", json.dumps(candidate, separators=(",", ":")))
    output("pr", candidate["pr"])


def result() -> None:
    """Fail closed on missing stages or a PR that changed during the builds."""
    states = json.loads(os.environ["NEEDS_JSON"])
    for stage in ("quality", "check"):
        state = states[stage]["result"]
        require(state == "success", f"{stage}: {state}")
    candidate = json.loads(states["quality"]["outputs"]["identity"])
    require(candidate == candidate_from_event(), "The candidate does not match the CI event")
    if candidate["pr"]:
        validate_live_pr(candidate, allow_closed=True)
    from check import report_ci_budget

    try:
        report_ci_budget(os.environ["PUBLIC_READ_TOKEN"])
    except (KeyError, ValueError, OSError) as error:
        print(f"CI timing unavailable: {error}")
    print(f"CI passed for {candidate['commit']}")


def main() -> None:
    """Run the candidate or final CI gate."""
    {"resolve": resolve, "result": result}[sys.argv[1]]()


if __name__ == "__main__":
    try:
        main()
    except (KeyError, ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
