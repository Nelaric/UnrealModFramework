# Copyright (c) 2026 Nelaric Contributors
"""Collect download links for the seven release files in the current Actions run."""

import json
import os
import sys
import time
from pathlib import Path
from urllib.request import Request, urlopen

from dependencies import HOSTS
from package import release_prefix


def artifacts() -> dict[str, int]:
    """List the available artifacts for this run, including successfully retried jobs."""
    api = os.environ["GITHUB_API_URL"]
    repo = os.environ["GITHUB_REPOSITORY"]
    run = os.environ["GITHUB_RUN_ID"]
    headers = {"Authorization": "Bearer " + os.environ["GH_TOKEN"], "Accept": "application/vnd.github+json"}
    url = f"{api}/repos/{repo}/actions/runs/{run}/artifacts?per_page=100"
    ids = {}
    page = 1
    while True:
        with urlopen(Request(f"{url}&page={page}", headers=headers), timeout=30) as response:
            batch = json.load(response)["artifacts"]
        for item in batch:
            if not item["expired"]:
                ids[item["name"]] = item["id"]
        if len(batch) < 100:
            return ids
        page += 1


def main() -> None:
    """Publish a single index without duplicating the seven archives."""
    prefix = release_prefix()
    names = [f"{prefix}-{host.name}{suffix}{host.extension}" for host in HOSTS.values() for suffix in ("", "-Full")]
    names.append(f"{prefix}-Source.tar.gz")
    for delay in (0, 5, 10, 20):
        time.sleep(delay)
        available = artifacts()
        missing = set(names) - available.keys()
        if not missing:
            break
    else:
        raise ValueError("Missing release files: " + ", ".join(sorted(missing)))

    repository = f"{os.environ['GITHUB_SERVER_URL']}/{os.environ['GITHUB_REPOSITORY']}"
    run = f"{repository}/actions/runs/{os.environ['GITHUB_RUN_ID']}"
    with Path(os.environ["GITHUB_STEP_SUMMARY"]).open("a", encoding="utf-8") as summary:
        print(f"## {prefix}\n\nCommit `{os.environ['GITHUB_SHA']}`\n", file=summary)
        for name in names:
            print(f"- [{name}]({run}/artifacts/{available[name]})", file=summary)


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, ValueError) as error:
        sys.exit(str(error))
