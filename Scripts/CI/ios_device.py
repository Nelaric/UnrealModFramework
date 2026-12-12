# Copyright (c) 2026 Nelaric Contributors
"""Provision a development build temporarily and launch its iOS app on Apple silicon."""

from __future__ import annotations

import base64
import fnmatch
import os
import plistlib
import secrets
import shlex
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from uuid import UUID

from development import json_object, require, write_json

WORK = Path(os.environ["RUNNER_TEMP"]) / "umf-development"
SIGNING = WORK / "signing"
KEYCHAIN = SIGNING / "probe.keychain-db"
PROFILE = SIGNING / "probe.mobileprovision"
STATE = SIGNING / "state.json"


def security(*args):
    # A command line can contain a password. Never propagate it through CalledProcessError.
    result = subprocess.run(["security", *args], capture_output=True, timeout=60)
    require(result.returncode == 0, f"Unable to complete temporary iOS signing step {args[0]}")
    return result.stdout


def provisioning_path(identifier):
    require(str(UUID(identifier)).upper() == identifier, "Invalid provisioning profile UUID")
    version = subprocess.check_output(["xcodebuild", "-version"], text=True).split()[1]
    folder = "Developer/Xcode/UserData" if int(version.split(".")[0]) >= 16 else "MobileDevice"
    return Path.home() / "Library" / folder / "Provisioning Profiles" / (identifier + ".mobileprovision")


def prepare():
    require(os.environ.get("UMF_P12") and os.environ.get("UMF_MOBILEPROVISION"), "Missing iOS signing inputs")
    SIGNING.mkdir(mode=0o700)
    PROFILE.write_bytes(base64.b64decode(os.environ["UMF_MOBILEPROVISION"], validate=True))
    profile = plistlib.loads(security("cms", "-D", "-i", PROFILE))
    team = os.environ["UMF_IOS_TEAM"]
    app_id = team + "." + os.environ["UMF_IOS_BUNDLE_ID"]
    entitlements = profile["Entitlements"]
    require(
        team in profile["TeamIdentifier"]
        and entitlements.get("get-task-allow")
        and fnmatch.fnmatchcase(app_id, entitlements["application-identifier"]),
        "Configure a matching Apple Development profile for the iPad app",
    )
    identifier = profile["UUID"].upper()
    installed = provisioning_path(identifier)
    keychains = shlex.split(security("list-keychains", "-d", "user").decode())
    write_json(STATE, {"keychains": keychains, "profile": "" if installed.exists() else identifier})

    password = secrets.token_hex(24)
    security("create-keychain", "-p", password, KEYCHAIN)
    security("set-keychain-settings", "-lut", "10800", KEYCHAIN)
    security("unlock-keychain", "-p", password, KEYCHAIN)
    with tempfile.NamedTemporaryFile(dir=SIGNING, suffix=".p12") as certificate:
        certificate.write(base64.b64decode(os.environ["UMF_P12"], validate=True))
        certificate.flush()
        security(
            "import",
            certificate.name,
            "-k",
            KEYCHAIN,
            "-P",
            os.environ["UMF_P12_PASSWORD"],
            "-T",
            "/usr/bin/codesign",
        )
    security("set-key-partition-list", "-S", "apple-tool:,apple:,codesign:", "-s", "-k", password, KEYCHAIN)
    security("list-keychains", "-d", "user", "-s", KEYCHAIN, *keychains)
    require(
        b"Apple Development" in security("find-identity", "-v", "-p", "codesigning", KEYCHAIN),
        "The temporary keychain has no valid Apple Development identity",
    )
    if not installed.exists():
        installed.parent.mkdir(parents=True, exist_ok=True)
        with installed.open("xb") as stream:
            stream.write(PROFILE.read_bytes())
    with (WORK / "ModProbe/Config/DefaultEngine.ini").open("a", encoding="utf-8") as stream:
        stream.write(f"\nIOSProvisioningProfile={identifier}\nIOSSigningIdentity=Apple Development\n")


def cleanup():
    if not STATE.is_file():
        PROFILE.unlink(missing_ok=True)
        return
    state = json_object(STATE)
    try:
        if KEYCHAIN.exists():
            security("list-keychains", "-d", "user", "-s", *state["keychains"])
            security("delete-keychain", KEYCHAIN)
    finally:
        if state["profile"] and PROFILE.is_file():
            installed = provisioning_path(state["profile"])
            if installed.is_file() and installed.read_bytes() == PROFILE.read_bytes():
                installed.unlink()
        PROFILE.unlink(missing_ok=True)
        STATE.unlink(missing_ok=True)


def device_app(archive, temporary):
    """Find the packaged iPad application, never an SDK stub, Mac game or simulator executable."""
    apps = list(archive.rglob("ModProbe.app"))
    if not apps:
        ipas = list(archive.rglob("*.ipa"))
        require(len(ipas) == 1, f"Expected one packaged iOS application, found {ipas}")
        subprocess.run(["ditto", "-x", "-k", ipas[0], temporary], check=True)
        apps = list((temporary / "Payload").glob("*.app"))
    require(len(apps) == 1, f"Expected one iOS application bundle, found {apps}")
    app = apps[0]
    info = plistlib.loads((app / "Info.plist").read_bytes())
    require(
        info["CFBundleIdentifier"] == os.environ["UMF_IOS_BUNDLE_ID"]
        and "iPhoneOS" in info["CFBundleSupportedPlatforms"]
        and 2 in info["UIDeviceFamily"],
        "The package must be a device build that supports iPad",
    )
    subprocess.run(["codesign", "--verify", "--strict", app], check=True)
    subprocess.run(["lipo", app / info["CFBundleExecutable"], "-verify_arch", "arm64"], check=True)
    return app


def launch(archive, token, logs):
    # LaunchServices opens the signed device app. The app checks isiOSAppOnMac before reporting success.
    with tempfile.TemporaryDirectory(dir=WORK) as directory:
        app = device_app(archive, Path(directory))
        log = logs / "ios.log"
        predicate = f'process == "ModProbe" AND eventMessage CONTAINS "{token}"'
        with log.open("wb") as stream:
            process = subprocess.Popen(
                ["/usr/bin/log", "stream", "--style", "compact", "--predicate", predicate],
                stdout=stream,
                stderr=subprocess.STDOUT,
            )
            try:
                time.sleep(1)
                subprocess.run(["/usr/bin/open", "-n", "-g", app], check=True, timeout=60)
                deadline = time.monotonic() + 180
                while time.monotonic() < deadline:
                    require(process.poll() is None, "The Mac log stream stopped unexpectedly")
                    text = log.read_text(encoding="utf-8", errors="replace")
                    require(f"UMF_LOAD_FAILED {token}" not in text, "iOS App on Mac failed the load probe")
                    if f"UMF_LOAD_OK {token}" in text:
                        return
                    time.sleep(1)
                raise TimeoutError(
                    "Missing iOS App on Mac result. Check profile eligibility and the Mac login session."
                )
            finally:
                process.terminate()
                process.wait(timeout=15)


if __name__ == "__main__":
    {"prepare": prepare, "cleanup": cleanup}[sys.argv[1]]()
