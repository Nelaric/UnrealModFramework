# Copyright (c) 2026 Nelaric Contributors
"""Verify the unsigned iPhoneOS Game and cooked content from the current job."""

from __future__ import annotations

import plistlib
import re
import subprocess

from development import require, sha256


def verify_device_executable(path):
    """Reject a simulator, Mac binary or library even when its CPU is arm64."""
    archs = subprocess.check_output(["xcrun", "lipo", "-archs", path], text=True).split()
    require(archs == ["arm64"], f"Expected an ARM64 device binary at {path}, got {archs}")
    header = subprocess.check_output(["xcrun", "otool", "-hv", path], text=True)
    require(re.search(r"\bEXECUTE\b", header), f"Not a Mach-O executable: {path}")
    build = subprocess.check_output(["xcrun", "vtool", "-show-build", path], text=True)
    require(re.search(r"(?m)^\s*platform\s+IOS\s*$", build), f"Expected an iPhoneOS executable: {path}")


def verify_products(game):
    """Require matching UBT output, unsigned device bundle and both Cook products."""
    receipt_path, receipt = game.receipt()
    linked = game.product(receipt["Launch"])
    app = receipt_path.parent / f"{game.target}.app"
    with (app / "Info.plist").open("rb") as stream:
        info = plistlib.load(stream)
    require(
        info["CFBundleIdentifier"] == "com.nelaric.modprobe"
        and info["CFBundleExecutable"] == game.target
        and "iPhoneOS" in info["CFBundleSupportedPlatforms"]
        and 2 in info["UIDeviceFamily"],
        "Expected the ModProbe iPhoneOS application with iPad support",
    )
    image = app / game.target
    verify_device_executable(image)
    commands = subprocess.check_output(["xcrun", "otool", "-l", image], text=True)
    require(
        "LC_CODE_SIGNATURE" not in commands
        and not (app / "_CodeSignature").exists()
        and not (app / "embedded.mobileprovision").exists(),
        "Expected an unsigned iOS application without a provisioning profile",
    )
    cooked = game.suite / "Saved" / "Cooked" / game.ubt_platform
    products = {
        "linked": linked,
        "executable": image,
        "entryMap": cooked / "Engine/Content/Maps/Entry.umap",
        "assetRegistry": cooked / game.project.stem / "AssetRegistry.bin",
    }
    for path in products.values():
        require(
            path.is_file() and path.stat().st_size > 0 and path.resolve().is_relative_to(game.suite),
            f"Invalid or missing iOS build product: {path}",
        )
    print("Verified unsigned iPhoneOS ARM64 Game, entry map and asset registry.")
    return {
        "configuration": game.configuration,
        "unsigned": True,
        "sha256": {key: sha256(path) for key, path in products.items()},
    }
