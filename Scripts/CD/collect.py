# Copyright (c) 2026 Nelaric Contributors
"""Transfer the current run's seven archives to the matching GitHub draft release."""

import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path
from tempfile import TemporaryDirectory
from urllib.parse import urlencode
from urllib.request import Request, urlopen

from dependencies import HOSTS
from package import VERSION_PATTERN, release_prefix


def github(path: str, *args: str) -> list[str]:
    """Use the runner's GitHub CLI for repository requests and authenticated artifact redirects."""
    return ["gh", "api", f"repos/{os.environ['GITHUB_REPOSITORY']}/{path}", *args]


def pages(path: str) -> list:
    """Read all pages, including drafts and artifacts from retried jobs."""
    return json.loads(subprocess.check_output(github(f"{path}?per_page=100", "--paginate", "--slurp")))


def artifacts(names: list[str]) -> dict[str, dict]:
    """Wait for all expected unexpired archives from this workflow run."""
    path = f"actions/runs/{os.environ['GITHUB_RUN_ID']}/artifacts"
    for delay in (0, 5, 10, 20):
        time.sleep(delay)
        available = {
            item["name"]: item for page in pages(path) for item in page["artifacts"] if not item["expired"]
        }
        missing = set(names) - available.keys()
        if not missing:
            return {name: available[name] for name in names}
    raise ValueError("Missing release files: " + ", ".join(sorted(missing)))


def draft_release(tag: str) -> dict:
    """Require an unambiguous draft. Never create, publish or edit a release by title."""
    matches = [release for page in pages("releases") for release in page if release["tag_name"] == tag]
    if len(matches) != 1 or not matches[0]["draft"]:
        raise ValueError(f"Expected exactly one draft release for {tag}")
    return matches[0]


def upload(release: dict, artifact: dict, name: str) -> dict:
    """Stream the unarchived Actions artifact to the draft under its chosen asset name."""
    url = release["upload_url"].split("{", 1)[0] + "?" + urlencode({"name": name})
    headers = {
        "Authorization": "Bearer " + os.environ["GH_TOKEN"],
        "Content-Type": "application/zip" if artifact["name"].endswith(".zip") else "application/gzip",
        "Content-Length": str(artifact["size_in_bytes"]),
    }
    with TemporaryDirectory() as directory:
        archive = Path(directory) / artifact["name"]
        with archive.open("wb") as output:
            subprocess.run(github(f"actions/artifacts/{artifact['id']}/zip"), stdout=output, check=True)
        if archive.stat().st_size != artifact["size_in_bytes"]:
            raise ValueError(f"Unexpected artifact size for {name}")
        with archive.open("rb") as stream:
            request = Request(url, data=stream, headers=headers, method="POST")
            with urlopen(request, timeout=300) as response:
                return json.load(response)


def matches(asset: dict, artifact: dict) -> bool:
    """Only accept a complete upload of the exact bytes recorded by Actions."""
    return (
        asset.get("state") == "uploaded"
        and asset.get("size") == artifact["size_in_bytes"]
        and asset.get("digest") == artifact["digest"]
    )


def update_draft(release: dict, packages: dict[str, dict], suffixes: list[str]) -> None:
    """Stage replacements before deleting any existing package. Leave unrelated attachments untouched."""
    existing = {asset["name"]: asset for asset in release["assets"]}
    selected = {}
    for name, artifact in packages.items():
        if matches(existing.get(name, {}), artifact):
            selected[name] = existing[name]
            continue
        # A retry can reuse a completed upload even if the previous run stopped before the rename.
        pending = f"{name}.pending-{artifact['digest'].removeprefix('sha256:')}"
        destination = pending if name in existing or pending in existing else name
        asset = existing.get(destination) or upload(release, artifact, destination)
        if not matches(asset, artifact):
            raise ValueError(f"Incomplete upload or digest mismatch for {name}")
        selected[name] = asset

    # A maintainer may have published or replaced the draft during the transfer.
    current = draft_release(release["tag_name"])
    if current["id"] != release["id"]:
        raise ValueError("The draft release changed during the upload")
    assets = {asset["id"]: asset for asset in current["assets"]}
    for name, artifact in packages.items():
        if not matches(assets.get(selected[name]["id"], {}), artifact):
            raise ValueError(f"Draft asset changed during the upload: {name}")
    for name, asset in selected.items():
        if name == asset["name"]:
            continue
        if name in existing:
            subprocess.run(github(f"releases/assets/{existing[name]['id']}", "-X", "DELETE"), check=True)
        command = github(f"releases/assets/{asset['id']}", "-X", "PATCH", "-f", f"name={name}")
        subprocess.run(command, stdout=subprocess.DEVNULL, check=True)

    # Only retire a previous complete set. An isolated attachment may have been added by hand.
    for name in existing.keys() - packages.keys():
        prefix = name.removesuffix("-Source.tar.gz")
        if prefix == name or not re.fullmatch(rf"UnrealModFramework-v{VERSION_PATTERN}", prefix):
            continue
        previous = [prefix + suffix for suffix in suffixes]
        if all(filename in existing for filename in previous):
            for filename in previous:
                subprocess.run(github(f"releases/assets/{existing[filename]['id']}", "-X", "DELETE"), check=True)


def main() -> None:
    """Update the version's draft and keep the original per-artifact links in the workflow summary."""
    prefix = release_prefix()
    suffixes = [f"-{host.name}{suffix}{host.extension}" for host in HOSTS.values() for suffix in ("", "-Full")]
    suffixes.append("-Source.tar.gz")
    release = draft_release(prefix.removeprefix("UnrealModFramework-"))
    packages = artifacts([prefix + suffix for suffix in suffixes])
    update_draft(release, packages, suffixes)

    repository = f"{os.environ['GITHUB_SERVER_URL']}/{os.environ['GITHUB_REPOSITORY']}"
    run = f"{repository}/actions/runs/{os.environ['GITHUB_RUN_ID']}"
    with Path(os.environ["GITHUB_STEP_SUMMARY"]).open("a", encoding="utf-8") as summary:
        print(f"## [{prefix}]({release['html_url']})\n\nCommit {os.environ['GITHUB_SHA']}\n", file=summary)
        for name, artifact in packages.items():
            print(f"- [{name}]({run}/artifacts/{artifact['id']})", file=summary)


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
