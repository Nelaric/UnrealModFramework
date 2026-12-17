# Copyright (c) 2026 Nelaric Contributors
"""Issue per-job encrypted download grants from main without executing any code from the PR."""

import json
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from urllib.error import HTTPError
from urllib.request import Request, build_opener

from build_matrix import EDITOR_JOBS, GAMES
from common import REPOSITORY, UMFCI_REPOSITORY, api, event, is_digest, require
from cook_engine import ARCHIVES, UMFCI_API, DirectDownload, read_checksums, release_record
from native_ubt import UBT_SOURCE_ASSET
from quality import validate_live_pr
from sdk_protocol import ACCESS_PATH, REPO_API, SDK_TAG, TOOL_FILES, check_link, install_age, response_name

# Immutable commit behind the SDK release tag. Tool files are read as data, never imported here.
TOOL_REF = "4dbfba4731139ffaf67f1fff6fb4002274341bd8"
TARGETS = {
    **{f"Check / {name}": f"{host.key}-editor" for host, name in EDITOR_JOBS.values()},
    **{f"Check / Game / {game.label}": f"{key}-game" for key, game in GAMES.items()},
}
REQUIRED_TARGETS = set(TARGETS.values())


def public(path):
    """Allow transient Actions API errors without abandoning every waiting platform."""
    for attempt in range(3):
        try:
            return api(REPO_API + path, os.environ["GH_TOKEN"])
        except OSError:
            if attempt == 2:
                raise
            time.sleep(2**attempt)


def candidate_for(run):
    """GitHub can omit pull_requests for forks. Use the actual local reusable workflow reference."""
    if run["event"] == "workflow_dispatch":
        require(run["head_branch"] == "main" and run["head_sha"] == os.environ["GITHUB_SHA"], "Expected main")
        return {"repository": REPOSITORY, "pr": 0, "commit": run["head_sha"], "head": "", "base": "", "branch": "main"}
    checks = [
        item
        for item in run["referenced_workflows"]
        if item["path"] == f"{REPOSITORY}/.github/workflows/check.yml@{item['sha']}"
    ]
    require(len(checks) == 1, "Expected one local Check workflow")
    check = checks[0]
    ref = re.fullmatch(r"refs/pull/([1-9][0-9]*)/merge", check["ref"])
    require(ref and is_digest(check["sha"], 40), "Expected a PR merge commit")
    return {
        "repository": REPOSITORY,
        "pr": int(ref[1]),
        "commit": check["sha"],
        "head": run["head_sha"],
        "base": os.environ["GITHUB_SHA"],
        "branch": "main",
    }


def validate_source(run, candidate):
    """Each response must still target the exact active CI attempt and live test merge."""
    current = public(f"/actions/runs/{run['id']}")
    require(
        current["run_attempt"] == run["run_attempt"]
        and current["status"] in {"queued", "in_progress"}
        and current["workflow_id"] == run["workflow_id"]
        and current["event"] == run["event"]
        and current["path"] == run["path"]
        and candidate_for(current) == candidate,
        "CI run changed or stopped",
    )
    if not candidate["pr"]:
        return
    pr = validate_live_pr(candidate, token=os.environ["GH_TOKEN"])
    require(
        pr["mergeable"] is True
        and pr["head"]["repo"]["id"] == current["head_repository"]["id"]
        and pr["head"]["ref"] == current["head_branch"],
        "Candidate is not the active PR source",
    )


def temporary_asset(asset, token):
    """Accept only a temporary CDN redirect; never pass a private token to the caller."""
    url = f"https://api.github.com{UMFCI_API}/releases/assets/{asset['id']}"
    request = Request(url, headers={"Accept": "application/octet-stream"})
    request.add_unredirected_header("Authorization", f"Bearer {token}")
    try:
        with build_opener(DirectDownload()).open(request, timeout=30):
            raise ValueError("Expected a signed Release redirect")
    except HTTPError as error:
        with error:
            require(error.code == 302, f"Cannot issue asset link (HTTP {error.code})")
            location = error.headers["Location"]
    check_link(location, 600)
    return {**asset, "url": location}


class Resources:
    """Keep only pinned metadata and small files in memory. Issue fresh URLs on demand."""

    def __init__(self, token):
        self.token = token
        self.release = release_record(SDK_TAG, token)
        self.sums = read_checksums(self.release["assets"]["SHA256SUMS"], token)
        self.source = release_record("v1.0.1", token)["assets"][UBT_SOURCE_ASSET]
        self.files = {}
        for name in TOOL_FILES:
            data = api(f"/repos/{UMFCI_REPOSITORY}/contents/{name}?ref={TOOL_REF}", token)
            require(data["encoding"] == "base64" and data["type"] == "file", "Invalid installer file")
            self.files[name] = data["content"]

    def manifest(self, target):
        host = GAMES[target.rsplit("-", 1)[0]].host.key
        name, count, expected = ARCHIVES[host]
        require(self.sums[name] == expected, "Unrecognized SDK archive")
        parts = [name] if count == 1 else [f"{name}.{i:03d}" for i in range(1, count + 1)]
        assets = {part: temporary_asset(self.release["assets"][part], self.token) for part in parts}
        return {
            "tag": SDK_TAG,
            "id": self.release["id"],
            "files": self.files,
            "assets": assets,
            "sums": {key: self.sums[key] for key in [name, *parts]},
            "source": temporary_asset(self.source, self.token),
        }


def live_request(job):
    """Only the requesting job's current step can bind a public artifact ID to a target."""
    for step in job.get("steps", []):
        match = re.fullmatch(r"Receive SDK ([1-9][0-9]*)\.([123])", step["name"])
        if match and step["status"] == "in_progress":
            return f"{match[1]}.{match[2]}"
    return None


def recipient_for(run, job, request):
    """Read the immutable name only. Never download, unzip or execute a PR artifact."""
    artifact_id = int(request.split(".")[0])
    artifact = public(f"/actions/artifacts/{artifact_id}")
    origin = artifact["workflow_run"]
    key = re.fullmatch(r"sdkey-([0-9]+)-(age1[a-z0-9]{58})", artifact["name"])
    require(
        key
        and int(key[1]) == run["run_attempt"]
        and artifact["id"] == artifact_id
        and not artifact["expired"]
        and origin["id"] == run["id"]
        and origin["repository_id"] == run["repository"]["id"]
        and origin["head_repository_id"] == run["head_repository"]["id"]
        and origin["head_sha"] == run["head_sha"]
        and artifact["created_at"] >= job["started_at"]
        and job["run_attempt"] == run["run_attempt"]
        and job["run_id"] == run["id"]
        and GAMES[TARGETS[job["name"]].rsplit("-", 1)[0]].host.runner in job["labels"],
        "Unrecognized SDK request",
    )
    return key[2]


def publish(directory, run, candidate, job, request, recipient, resources):
    """Validate again after resolving the files. Only ciphertext crosses the artifact boundary."""
    target = TARGETS[job["name"]]
    name = response_name(run["id"], run["run_attempt"], request)
    manifest = resources.manifest(target)
    validate_source(run, candidate)
    active = public(f"/actions/jobs/{job['id']}")
    if active["status"] != "in_progress" or live_request(active) != request:
        return
    manifest.update(candidate=candidate, target=target, request=name, issuer=int(os.environ["GITHUB_RUN_ID"]))
    path = directory / f"{name}.age"
    try:
        subprocess.run(
            [directory / "age", "-r", recipient, "-o", path],
            input=json.dumps(manifest).encode(),
            check=True,
            env={},
        )
        # Only the Actions runtime credentials are needed to upload the encrypted file.
        env = {key: value for key, value in os.environ.items() if key.startswith(("ACTIONS_", "RUNNER_", "GITHUB_"))}
        subprocess.run([os.environ["NODE"], os.environ["UPLOADER"], name, path], env=env, check=True)
    finally:
        path.unlink(missing_ok=True)
    print(f"Delivered {target} for CI job {job['id']}")


def done(job):
    """A runner needs no further links after installation, including while tests continue."""
    return job["status"] == "completed" or any(
        step["name"] == "Close SDK session" and step["status"] == "completed" for step in job.get("steps", [])
    )


def serve(directory, source, token):
    """Wait only for SDK setup, including late Apple runners and partial re-runs."""
    run_id, attempt = source["id"], source["run_attempt"]
    print(f"Waiting for SDK requests from CI {run_id}, attempt {attempt}")
    served = set()
    resources = None
    candidate = None
    while True:
        run = public(f"/actions/runs/{run_id}")
        if run["status"] == "completed" or run["run_attempt"] != attempt:
            return
        # A queued Apple job can put the whole run back into queued while other jobs are running.
        # Only an in-progress job with a live SDK request is eligible to receive a response.
        jobs = public(f"/actions/runs/{run_id}/attempts/{attempt}/jobs?per_page=100")["jobs"]
        targets = [job for job in jobs if job["name"] in TARGETS]
        # Older workflows have one job per target. Wait for every listed job, including
        # queued jobs sharing a host, even when another job has already installed that SDK.
        scheduled = {TARGETS[job["name"]] for job in targets}
        if targets and (scheduled == REQUIRED_TARGETS or attempt > 1) and all(done(job) for job in targets):
            return
        for job in targets:
            request = live_request(job)
            if job["status"] != "in_progress" or not request or request in served:
                continue
            print(f"Serving {TARGETS[job['name']]} for job {job['id']}, request {request}")
            candidate = candidate or candidate_for(run)
            validate_source(run, candidate)
            key = recipient_for(run, job, request)
            if resources is None:
                install_age(directory)
                resources = Resources(token)
            publish(directory, run, candidate, job, request, key, resources)
            served.add(request)
        time.sleep(15 if not served else 20)


def main():
    source = event()["workflow_run"]
    names = ["ci.yml", "cd.yml"] if source["event"] == "workflow_dispatch" else ["ci.yml"]
    workflow = source["path"].removeprefix(".github/workflows/")
    require(
        os.environ["GITHUB_REPOSITORY"] == source["repository"]["full_name"] == REPOSITORY
        and os.environ["GITHUB_WORKFLOW_REF"] == f"{REPOSITORY}/{ACCESS_PATH}@refs/heads/main"
        and os.environ["GITHUB_EVENT_NAME"] == "workflow_run"
        and source["event"] in {"pull_request", "workflow_dispatch"}
        and workflow in names
        and source["path"] == f".github/workflows/{workflow}"
        and source["workflow_id"] == public(f"/actions/workflows/{workflow}")["id"],
        "Expected upstream PR CI or a manual main build",
    )
    with tempfile.TemporaryDirectory(dir=os.environ["RUNNER_TEMP"]) as temp:
        serve(Path(temp), source, os.environ.pop("SDK_TOKEN"))


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        # Network and archive exceptions can contain a signed URL. Keep diagnostic text bounded.
        trace = error.__traceback__
        while trace.tb_next and trace.tb_next.tb_frame.f_code.co_filename == __file__:
            trace = trace.tb_next
        print(f"SDK authorization stopped at line {trace.tb_lineno} ({type(error).__name__})", file=sys.stderr)
        sys.exit(1)
