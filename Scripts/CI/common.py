# Copyright (c) 2026 Nelaric Contributors
"""Common GitHub event, checkout and engine configuration helpers."""

from __future__ import annotations

import hashlib
import json
import os
import re
import subprocess
from pathlib import Path
from urllib.request import Request, urlopen

CONTROL = Path(__file__).resolve().parents[2]
REPOSITORY = "Nelaric/UnrealModFramework"
UMFCI_REPOSITORY = "Nelaric/UMFCI"
APPROVAL_ENVIRONMENT = "development-ci-approval"
FORK_WORKFLOW = f"{REPOSITORY}/.github/workflows/fork-ci.yml@refs/heads/main"
ENGINE_VERSION = "5.6.1"
ENGINE_CONFIGURATION = "Development"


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
        "User-Agent": "umf-ci",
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


def fork_candidate(payload: dict) -> dict:
    """Parse the untrusted preflight title. The approval workflow must verify it against the live PR."""
    run = payload["workflow_run"]
    require(
        payload["repository"]["full_name"] == os.environ["GITHUB_REPOSITORY"] == REPOSITORY
        and os.environ["GITHUB_REF"] == "refs/heads/main"
        and os.environ["GITHUB_WORKFLOW_REF"] == FORK_WORKFLOW
        and run["event"] == "pull_request"
        and run["path"] == ".github/workflows/ci.yml",
        "Expected the main branch Fork CI workflow following a PR run of CI",
    )
    # GitHub can omit pull_requests for forks. Never substitute the latest merge SHA on a rerun.
    match = re.fullmatch(r"Fork PR ([1-9][0-9]*) at ([0-9a-f]{40})", run["display_title"])
    require(match and is_digest(run["head_sha"], 40), "Invalid fork preflight identity")
    return {
        "repository": REPOSITORY,
        "commit": match[2],
        "pr": int(match[1]),
        "base": os.environ["GITHUB_SHA"],
        "head": run["head_sha"],
        "branch": "main",
    }


def candidate_from_event() -> dict:
    """Bind the source and merge parents to the caller event."""
    payload = event()
    if os.environ["GITHUB_EVENT_NAME"] == "workflow_run":
        return fork_candidate(payload)
    repo = os.environ["GITHUB_REPOSITORY"]
    commit = os.environ["GITHUB_SHA"]
    require(is_digest(commit, 40), "Expected an exact candidate commit SHA")
    number = 0
    if os.environ["GITHUB_EVENT_NAME"] == "pull_request":
        number = payload["number"]
        require(
            type(number) is int and number > 0 and os.environ["GITHUB_REF"] == f"refs/pull/{number}/merge",
            "Expected a PR test merge ref",
        )
    candidate = {
        "repository": repo,
        "commit": commit,
        "pr": number,
        "base": "",
        "head": "",
        "branch": "main",
    }
    if number:
        pr = payload["pull_request"]
        candidate.update(base=pr["base"]["sha"], head=pr["head"]["sha"], branch=pr["base"]["ref"])
        require(is_digest(candidate["head"], 40) and is_digest(candidate["base"], 40), "Invalid PR head or base SHA")
    return candidate


def verify_checkout(source, candidate):
    """Verify the selected commit and the base/head order of a PR test merge."""

    def git(*args):
        return subprocess.check_output(["git", "-C", str(source), *args], text=True).strip()

    require(candidate["repository"] == os.environ["GITHUB_REPOSITORY"], "Unexpected source repository")
    require(candidate["commit"] == candidate_from_event()["commit"], "Unexpected source commit")
    require(git("rev-parse", "HEAD") == candidate["commit"], "The checkout differs from the selected candidate")
    if candidate["pr"]:
        parents = git("show", "-s", "--format=%P", "HEAD").split()
        require(
            parents == [candidate["base"], candidate["head"]], "PR merge parents differ from the selected base and head"
        )


def engine_release_tag():
    tag = os.environ.get("UMFCI_RELEASE_TAG", "")
    require(
        re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", tag) and tag.lower() != "latest",
        "Set UMFCI_RELEASE_TAG to an explicit UMFCI release tag",
    )
    return tag
