# Copyright (c) 2026 Nelaric Contributors
"""Shared SDK transfer format and pinned age executables for ephemeral GitHub runners."""

import base64
import hashlib
import io
import json
import os
import platform
import tarfile
import time
from datetime import datetime
from pathlib import Path
from urllib.parse import parse_qs, urlsplit
from urllib.request import urlopen
from zipfile import ZipFile

from common import REPOSITORY, require

REPO_API = f"/repos/{REPOSITORY}"
ACCESS_PATH = ".github/workflows/sdk-access.yml"
SDK_TAG = "v1.3.0"
# Keep the bootstrap tools independent of the PR and never expose the rest of the private checkout.
TOOL_FILES = (
    "global.json",
    "requirements.txt",
    "Config/PackagePolicy.json",
    "Config/Runners.json",
    "Config/Targets.json",
    "Scripts/dependencies.py",
    "Scripts/matrix.py",
    "Scripts/metrics.py",
    "Scripts/platforms.py",
    "Scripts/resolve_dependencies.py",
    "Scripts/runner_probe.py",
    "Scripts/targets.py",
)
AGE = {
    "Linux": ("linux-amd64.tar.gz", "bdc69c09cbdd6cf8b1f333d372a1f58247b3a33146406333e30c0f26e8f51377"),
    "Darwin": ("darwin-arm64.tar.gz", "01120ea2cbf0463d4c6bd767f99f3271bbed1cdc8a9aa718a76ba1fe4f01998b"),
    "Windows": ("windows-amd64.zip", "c56e8ce22f7e80cb85ad946cc82d198767b056366201d3e1a2b93d865be38154"),
}


def install_age(directory: Path) -> None:
    """Install only age and age-keygen from a digest-pinned upstream release."""
    archive, digest = AGE[platform.system()]
    url = f"https://github.com/FiloSottile/age/releases/download/v1.3.1/age-v1.3.1-{archive}"
    with urlopen(url, timeout=60) as response:
        raw = response.read(32 * 1024 * 1024)
    require(hashlib.sha256(raw).hexdigest() == digest, "Invalid age distribution")
    for executable in ("age", "age-keygen"):
        path = directory / (executable + (".exe" if os.name == "nt" else ""))
        member = f"age/{path.name}"
        if os.name == "nt":
            with ZipFile(io.BytesIO(raw)) as package:
                path.write_bytes(package.read(member))
        else:
            with tarfile.open(fileobj=io.BytesIO(raw), mode="r:gz") as package:
                path.write_bytes(package.extractfile(member).read())
            path.chmod(0o700)


def check_link(url: str, minimum: int) -> None:
    """Use the earlier advertised deadline even when a CDN accepts an older cached URL."""
    parsed = urlsplit(url)
    require(
        parsed.scheme == "https" and parsed.netloc == "release-assets.githubusercontent.com",
        "Unexpected SDK asset host",
    )
    query = parse_qs(parsed.query)
    expiry = datetime.fromisoformat(query["se"][0]).timestamp()
    payload = query["jwt"][0].split(".")[1]
    jwt_expiry = json.loads(base64.urlsafe_b64decode(payload + "=" * (-len(payload) % 4)))["exp"]
    require(min(expiry, int(jwt_expiry)) > time.time() + minimum, "SDK download link is expiring")


def response_name(run, attempt, request):
    """Scope responses to GitHub's immutable request ID, including partial re-runs."""
    return f"sdk-grant-{run}-{attempt}-{request}"
