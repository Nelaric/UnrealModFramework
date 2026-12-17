# Copyright (c) 2026 Nelaric Contributors
"""Bootstrap a single runner from an authenticated, encrypted SDK Access response."""

import base64
import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from zipfile import ZipFile

from build_matrix import GAMES
from common import CONTROL, api, candidate_from_event, engine_release_tag, open_api, output, require
from cook_engine import install_engine
from sdk_protocol import ACCESS_PATH, REPO_API, SDK_TAG, TOOL_FILES, check_link, install_age, response_name

ROOT = Path(os.environ["RUNNER_TEMP"]) / "sdk-access"
IDENTITY = ROOT / "identity.txt"
MAX_PACKAGE = 2 * 1024 * 1024


def prepare():
    """Keep the private key outside the checkout and all diagnostic directories."""
    ROOT.mkdir(mode=0o700)
    install_age(ROOT)
    generator = ROOT / ("age-keygen.exe" if os.name == "nt" else "age-keygen")
    subprocess.run([generator, "-o", IDENTITY], stderr=subprocess.DEVNULL, check=True)
    key = subprocess.check_output([generator, "-y", IDENTITY], text=True).strip()
    (ROOT / "public.txt").write_text(key, encoding="ascii")
    output("name", f"sdkey-{os.environ['GITHUB_RUN_ATTEMPT']}-{key}")


def wait_for_response(name, candidate):
    """Only trust artifacts of the expected workflow on the reviewed default branch commit."""
    token = os.environ["GH_TOKEN"]
    workflow = api(f"{REPO_API}/actions/workflows/sdk-access.yml", token)
    require(workflow["path"] == ACCESS_PATH, "Invalid SDK Access path")
    expected = candidate["base"] or candidate["commit"]
    deadline = time.monotonic() + 120
    while time.monotonic() < deadline:
        results = api(f"{REPO_API}/actions/artifacts?name={name}", token)
        for item in results["artifacts"]:
            if item["name"] != name or item["expired"]:
                continue
            issuer = item["workflow_run"]["id"]
            run = api(f"{REPO_API}/actions/runs/{issuer}", token)
            if (
                run["workflow_id"] == workflow["id"]
                and run["path"] == ACCESS_PATH
                and run["event"] == "workflow_run"
                and run["head_branch"] == "main"
                and run["head_sha"] == expected
            ):
                return issuer, item
        time.sleep(8)
    raise TimeoutError("No matching SDK Access reply in 120 seconds")


def decrypt(name, item):
    """Read just the expected ciphertext, never extract archive paths or persist links."""
    require(0 < item["size_in_bytes"] <= MAX_PACKAGE, "Invalid response size")
    with open_api(f"{REPO_API}/actions/artifacts/{item['id']}/zip", os.environ["GH_TOKEN"]) as response:
        data = response.read(MAX_PACKAGE + 1)
    require(len(data) <= MAX_PACKAGE and item["digest"] == "sha256:" + hashlib.sha256(data).hexdigest(), "Bad digest")
    with ZipFile(io.BytesIO(data)) as archive:
        path = f"{name}.age"
        require(archive.namelist() == [path] and archive.getinfo(path).file_size <= MAX_PACKAGE, "Bad SDK package")
        ciphertext = archive.read(path)
    age = ROOT / ("age.exe" if os.name == "nt" else "age")
    raw = subprocess.check_output([age, "-d", "-i", IDENTITY], input=ciphertext, stderr=subprocess.DEVNULL)
    return json.loads(raw)


def receive(revision):
    """Finish all private downloads before handing the installed SDK to the build."""
    attempt = os.environ["GITHUB_RUN_ATTEMPT"]
    request = os.environ["REQUEST_ID"]
    require(request.isdecimal() and revision in ("1", "2", "3"), "Invalid request")
    name = response_name(os.environ["GITHUB_RUN_ID"], attempt, f"{request}.{revision}")
    candidate = candidate_from_event()
    target = os.environ["CI_TARGET"]
    issuer, item = wait_for_response(name, candidate)
    manifest = decrypt(name, item)
    require(
        manifest["issuer"] == issuer
        and manifest["request"] == name
        and manifest["target"] == target
        and manifest["candidate"] == candidate
        and manifest["tag"] == SDK_TAG == engine_release_tag(),
        "Mismatched SDK grant",
    )
    for asset in [*manifest["assets"].values(), manifest["source"]]:
        check_link(asset["url"], 300)
    require(set(manifest["files"]) == set(TOOL_FILES), "Unexpected installer files")
    host = GAMES[target.rsplit("-", 1)[0]].host.key
    work = ROOT.parent / "umf-development"
    work.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work) as scratch:
        sdk = Path(scratch) / "sdk"
        install_engine(CONTROL, host, manifest, sdk, "")
        for filename in TOOL_FILES:
            path = Path("umfci") / filename
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(base64.b64decode(manifest["files"][filename]))
        sdk.rename(work / "sdk")
    print(f"Installed verified SDK {SDK_TAG} for {target}")


if __name__ == "__main__":
    try:
        if sys.argv[1] == "prepare":
            prepare()
        else:
            receive(sys.argv[1])
            IDENTITY.unlink()
    except Exception as error:
        # Signed URLs can be embedded in HTTP exceptions. Never print response bodies or arguments.
        trace = error.__traceback__
        while trace.tb_next and trace.tb_next.tb_frame.f_code.co_filename == __file__:
            trace = trace.tb_next
        print(f"SDK transfer stopped at line {trace.tb_lineno} ({type(error).__name__})", file=sys.stderr)
        sys.exit(1)
