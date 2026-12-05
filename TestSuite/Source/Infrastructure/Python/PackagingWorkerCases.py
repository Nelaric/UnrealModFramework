# Copyright (c) 2026 Nelaric Contributors
"""Exercise SDK-managed toolchain selection on the authoring machine."""

import os
from pathlib import Path
from unittest.mock import patch

from .PackagingServiceCases import production, rejects
from .PackagingV5 import encode
from .TestContext import expect_equal


def put(path: Path, data: bytes = b"fixture") -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def provision_toolchain(damaged: bool) -> None:
    """Build a test SDK tree and exercise the environment used by the local packager."""
    toolchain = production("Toolchain")
    work = Path.cwd().resolve()
    engine = work / "Engine"
    sdk = work / "SDK/Toolchains"
    linux = sdk / "Linux"
    version = "v25-test"
    put(engine / "Config/Linux/Linux_SDK.json", encode({"MainVersion": version}))
    dotnet = put(engine / "Binaries/ThirdParty/DotNet/8.0.412/win-x64/dotnet.exe")
    for target in ("x86_64-w64-mingw32", "aarch64-w64-mingw32"):
        put(sdk / "Windows/bin" / f"{target}-clang++.exe")
    for target in ("x86_64-unknown-linux-gnu", "aarch64-unknown-linux-gnueabi"):
        put(linux / target / "bin/clang++.exe")
    marker = put(linux / "ToolchainVersion.txt", version.encode("ascii"))
    inherited = str(work / "OutsideSDK")
    with (
        patch.object(toolchain, "WINDOWS", True),
        patch.object(toolchain, "uat", return_value=[dotnet]),
        patch.dict(os.environ, {"LINUX_MULTIARCH_ROOT": inherited, "UE_SDKS_ROOT": inherited}),
    ):
        if damaged:
            marker.write_text("v24-other", encoding="ascii")
            with rejects("expected UE's v25-test"):
                toolchain.local_environment(engine, sdk, work)
            marker.write_text(version, encoding="ascii")
            (linux / "aarch64-unknown-linux-gnueabi/bin/clang++.exe").unlink()
            with rejects("missing its x64 or ARM64 UE Linux sysroot"):
                toolchain.local_environment(engine, sdk, work)
        else:
            environment = toolchain.local_environment(engine, sdk, work)
            expect_equal(environment["LINUX_MULTIARCH_ROOT"], str(linux), "Use the Linux toolchain inside the game SDK")
            expect_equal(environment["DOTNET_ROOT"], str(dotnet.parent), "Use .NET bundled with UE")
            expect_equal(environment["PATH"].split(os.pathsep)[0], str(dotnet.parent), "Prefer bundled .NET in UAT")
            expect_equal(environment.get("UE_SDKS_ROOT"), None, "Ignore external AutoSDK configuration for the job")
        expect_equal(os.environ["LINUX_MULTIARCH_ROOT"], inherited, "Preserve the author's environment")
