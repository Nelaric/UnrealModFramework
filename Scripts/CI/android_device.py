# Copyright (c) 2026 Nelaric Contributors
"""Run the Android ARM64 build on a KVM-backed x86_64 Android image with ARM translation."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from zipfile import ZipFile

from development import require

AVD = "ModProbe"
# The API 30 translator traps on an ARM64 SIMD instruction during Unreal startup.
IMAGE = "system-images;android-36;google_apis;x86_64"
APP = "com.nelaric.modprobe"
NDK = "27.2.12479018"
SERIAL = "emulator-5554"


def sdk():
    directory = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    require(directory, "The Linux host needs the Android SDK command-line tools")
    return Path(directory).resolve(strict=True)


def prepare():
    root = sdk()
    kvm = Path("/dev/kvm")
    require(kvm.exists(), "The Android job requires a Linux runner with KVM")
    if not os.access(kvm, os.R_OK | os.W_OK):
        subprocess.run(["sudo", "setfacl", "-m", f"u:{os.getuid()}:rw", kvm], check=True)
    java = os.environ.get("JAVA_HOME_17_X64") or os.environ.get("JAVA_HOME")
    require(java and (Path(java) / "bin/java").is_file(), "The Android build needs JDK 17")
    tools = root / "cmdline-tools/latest/bin"
    packages = [
        "platform-tools",
        "platforms;android-34",
        "build-tools;35.0.1",
        "cmake;3.22.1",
        f"ndk;{NDK}",
        "emulator",
        IMAGE,
    ]
    user_home = Path(os.environ["RUNNER_TEMP"]) / "umf-android"
    avds = user_home / "avd"
    avds.mkdir(parents=True, exist_ok=True)
    android = {"ANDROID_USER_HOME": str(user_home), "ANDROID_AVD_HOME": str(avds), "JAVA_HOME": java}
    environment = {**os.environ, **android}
    subprocess.run(
        [tools / "sdkmanager", *packages], check=True, env=environment, stdin=subprocess.DEVNULL, timeout=1200
    )
    ndk = root / "ndk" / NDK
    require((ndk / "source.properties").is_file(), f"Missing Android NDK version metadata in {ndk}")
    subprocess.run(
        [tools / "avdmanager", "create", "avd", "--name", AVD, "--package", IMAGE],
        input="no\n",
        text=True,
        env=environment,
        timeout=120,
        check=True,
    )
    require(
        (avds / f"{AVD}.ini").is_file() and (avds / f"{AVD}.avd/config.ini").is_file(),
        f"avdmanager did not create {AVD} under {avds}",
    )
    gradle_home = user_home / "gradle"
    gradle_home.mkdir(exist_ok=True)
    shutil.copyfile(Path(__file__).with_name("android.init.gradle"), gradle_home / "init.gradle")
    with Path(os.environ["GITHUB_ENV"]).open("a", encoding="utf-8") as stream:
        for key, value in {
            "ANDROID_HOME": root,
            "ANDROID_SDK_ROOT": root,
            "NDKROOT": ndk,
            "NDK_ROOT": ndk,
            "ANDROID_NDK_ROOT": ndk,
            "GRADLE_USER_HOME": gradle_home,
            **android,
        }.items():
            stream.write(f"{key}={value}\n")


def select_apk(archive):
    images = []
    for apk in archive.rglob("*.apk"):
        if apk.name.startswith("AFS_"):
            continue
        with ZipFile(apk) as package:
            if "lib/arm64-v8a/libUnreal.so" in package.namelist():
                images.append(apk)
    require(len(images) == 1, f"Expected one packaged ARM64 Game APK, got {images}")
    return images[0]


def run_on_device(process, apk, token, logs):
    adb = sdk() / "platform-tools/adb"

    def device(*args, check=True, timeout=30):
        return subprocess.run(
            [adb, "-s", SERIAL, *args],
            capture_output=True,
            text=True,
            errors="replace",
            check=check,
            timeout=timeout,
        ).stdout.strip()

    deadline = time.monotonic() + 300
    while time.monotonic() < deadline:
        if process.poll() is not None:
            tail = (logs / "emulator.log").read_text(encoding="utf-8", errors="replace")[-3000:]
            raise RuntimeError(f"Android Emulator terminated during startup\n{tail}")
        if device("shell", "getprop", "sys.boot_completed", check=False) == "1":
            break
        time.sleep(2)
    else:
        raise TimeoutError("AVD did not complete boot")
    abis = device("shell", "getprop", "ro.product.cpu.abilist").split(",")
    require("x86_64" in abis and "arm64-v8a" in abis, f"{IMAGE} lacks ARM64 translation: {abis}")
    result = device("install", "-g", apk, timeout=180)
    require("Success" in result, f"APK installation failed: {result}")
    package = device("shell", "dumpsys", "package", APP)
    require("primaryCpuAbi=arm64-v8a" in package, "Android did not select the ARM64 game image")
    activity = device("shell", "cmd", "package", "resolve-activity", "--brief", APP).splitlines()
    require(activity and activity[-1].startswith(APP + "/"), f"Missing launch activity for {APP}")
    device("logcat", "-c")
    path = logs / "logcat.log"
    with (
        path.open("wb") as stream,
        subprocess.Popen(
            [adb, "-s", SERIAL, "logcat", "-v", "threadtime"], stdout=stream, stderr=subprocess.STDOUT
        ) as logger,
    ):
        try:
            started = device("shell", "am", "start", "-W", "-n", activity[-1], timeout=90)
            require("Status: ok" in started, f"Activity start failed: {started}")
            wait_for_load(process, logger, path, token)
        finally:
            logger.kill()


def wait_for_load(process, logger, path, token):
    deadline = time.monotonic() + 180
    while time.monotonic() < deadline:
        require(process.poll() is None, "Emulator stopped before the game reported its result")
        log = path.read_text(encoding="utf-8", errors="replace")
        require(f"UMF_LOAD_FAILED {token}" not in log, "Game rejected a Mod on Android")
        if f"UMF_LOAD_OK {token}" in log:
            return
        require(logger.poll() is None, f"Android logcat stopped before the game reported its result\n{log[-1500:]}")
        lines = log.splitlines()
        if any(f"Process {APP} (pid " in line and "has died" in line for line in lines):
            details = "\n".join(
                line
                for line in lines
                if any(word in line for word in ("AndroidRuntime:", "ndk_translation", "Fatal signal", " UE "))
            )
            raise RuntimeError(f"Android game exited before confirming Mod loads\n{details[-3000:]}")
        time.sleep(2)
    raise TimeoutError("No matching Android Mod load result in logcat")


def launch(archive, token, logs):
    apk = select_apk(archive)
    command = [
        sdk() / "emulator/emulator",
        "-avd",
        AVD,
        "-port",
        SERIAL.split("-")[1],
        "-accel",
        "on",
        "-no-window",
        "-no-audio",
        "-no-snapshot",
        "-no-boot-anim",
        "-gpu",
        "swiftshader_indirect",
        "-memory",
        "3072",
    ]
    with (logs / "emulator.log").open("wb") as stream:
        process = subprocess.Popen(command, stdout=stream, stderr=subprocess.STDOUT)
        try:
            run_on_device(process, apk, token, logs)
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=20)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    if sys.argv[1:] != ["prepare"]:
        sys.exit("Expected prepare")
    prepare()
