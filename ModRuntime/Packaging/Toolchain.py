# Copyright (c) 2026 Nelaric Contributors
"""UE tools and SDK-managed compilers for local Mod packaging."""

import os
import platform
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from urllib.parse import urlsplit
from urllib.request import urlopen

from AuthorSources import module_include_paths
from NativeReflection import generate
from Submit import NATIVE_UNITS, hash_file, read_json, require

WINDOWS = os.name == "nt"
MAC = sys.platform == "darwin"
HOST = "Win64" if WINDOWS else "Mac" if MAC else "Linux"
CPU = "arm64" if platform.machine().lower() in ("arm64", "aarch64") else "x64"
HEADLESS = ["-skipminspeccheck", "-buildmachine", "-notracethreading"] if MAC else []
PACKAGE_FOR_HOST = {"Win64": "windows-linux", "Mac": "macos"}
LINUX_TRIPLES = {"x64": "x86_64-unknown-linux-gnu", "arm64": "aarch64-unknown-linux-gnueabi"}
WINDOWS_TRIPLES = {"x64": "x86_64-w64-mingw32", "arm64": "aarch64-w64-mingw32"}
ENTRY = """#include "ModExtensionABI.h"
#ifdef __cplusplus
extern "C"
#endif
UMF_EXTENSION_EXPORT uint32_t UMF_EXTENSION_CALL UMF_RegisterExtensionsV1(
    const UMF_ExtensionHostV1*, uint64_t, UMF_ExtensionSessionV1*);
"""


def run(args, cwd, environment=None):
    """Preserve the failing tool and its diagnostics in the task log."""
    with tempfile.TemporaryFile() as log:
        result = subprocess.run(
            args,
            cwd=cwd,
            env=environment,
            stdin=subprocess.DEVNULL,
            stdout=log,
            stderr=subprocess.STDOUT,
            timeout=6 * 3600,
        )
        if result.returncode:
            end = log.tell()
            log.seek(0)
            errors = []
            for line in log:
                if re.search(rb"\b(error|fatal|exception)\b", line, re.IGNORECASE):
                    errors.append(line[:512].decode("utf-8", "replace").strip())
                    if len(errors) == 12:
                        break
            log.seek(max(0, end - 8000))
            errors.append(log.read().decode("utf-8", "replace"))
            raise RuntimeError(f"{Path(args[0]).name} failed ({result.returncode}):\n" + "\n".join(errors))


def uat(engine):
    family = "win" if WINDOWS else "mac" if MAC else "linux"
    executable = "dotnet.exe" if WINDOWS else "dotnet"
    net = engine / "Binaries/ThirdParty/DotNet"
    candidates = sorted(net.glob(f"*/{family}-{CPU}/{executable}"))
    tool = engine / "Binaries/DotNET/AutomationTool/AutomationTool.dll"
    require(candidates and tool.is_file(), f"Missing UAT or bundled .NET for {family}-{CPU} in {engine}")
    return [candidates[-1], tool, "-WaitForUATMutex"]


def editor(engine):
    path = {
        "Win64": "Win64/UnrealEditor-Cmd.exe",
        "Mac": "Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor",
        "Linux": "Linux/UnrealEditor",
    }[HOST]
    return (engine / "Binaries" / path).resolve(strict=True)


def editor_environment(engine, project, environment):
    if HOST != "Linux":
        return environment
    binaries = Path("Binaries/Linux")
    project_root = project.parent
    roots = [engine, project_root]
    roots.extend(descriptor.parent for descriptor in sorted((project_root / "Plugins").rglob("*.uplugin")))
    libraries = [str(root / binaries) for root in roots if (root / binaries).is_dir()]
    environment = (environment if environment is not None else os.environ).copy()
    if previous := environment.get("LD_LIBRARY_PATH"):
        libraries.append(previous)
    environment["LD_LIBRARY_PATH"] = os.pathsep.join(libraries)
    return environment


def cook(engine, project, stage, game, extra, environment=None):
    args = [
        *uat(engine),
        "BuildCookRun",
        "-nop4",
        "-unattended",
        "-utf8output",
        "-nocompile",
        "-nocompileeditor",
        "-skipbuild",
        "-cook",
        "-stage",
        "-pak",
        f"-project={project}",
        f"-stagingdirectory={stage}",
        "-clientconfig=" + game["cookConfiguration"],
        "-targetplatform=" + game["targetPlatform"],
        "-clientarchitecture=" + game["targetArchitecture"],
        "-iostore" if game["backend"] == "IoStore" else "-skipiostore",
    ]
    if HEADLESS:
        args.append("-AdditionalCookerOptions=" + " ".join(HEADLESS))
    run([*args, *extra], project.parent, editor_environment(engine, project, environment))


def msvc_version(compiler):
    output = subprocess.run(
        [compiler, "/Bv"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False
    ).stdout
    # cl reports 19.x for the 14.x toolset version used by UBT.
    number = re.search(rb"\b19\.(\d+\.\d+)\b", output)
    require(number, f"Could not identify the MSVC version of {compiler}.")
    return "14." + number[1].decode("ascii")


def pinned_msvc_family(vc, arch, version):
    prefix = ".".join(version.split(".")[:2])
    for directory in sorted((vc / "Tools/MSVC").glob(prefix + ".*"), reverse=True):
        compiler = directory / "bin/Hostx64" / arch / "cl.exe"
        if compiler.is_file() and (
            directory.name == version or directory.name.startswith(version + ".") or msvc_version(compiler) == version
        ):
            return directory.name
    return None


def msvc(arch):
    vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    args = [
        vswhere,
        "-products",
        "*",
        "-property",
        "installationPath",
        "-utf8",
        "-requires",
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
    ]
    if arch == "arm64":
        args.append("Microsoft.VisualStudio.Component.VC.Tools.ARM64")
    roots = subprocess.check_output(args, stdin=subprocess.DEVNULL).decode("utf-8-sig").splitlines()
    version = os.getenv("UMF_MSVC_VERSION", "")
    sdk = os.getenv("UMF_WINDOWS_SDK_VERSION", "")
    for field in (version, sdk):
        require(not field or re.fullmatch(r"[0-9]+(?:\.[0-9]+)*", field), "Invalid pinned MSVC or Windows SDK version.")
    for root in roots:
        vc = Path(root) / "VC"
        family = pinned_msvc_family(vc, arch, version) if version else None
        if version and not family:
            continue
        setup = vc / "Auxiliary/Build/vcvarsall.bat"
        target = "x64" if arch == "x64" else "x64_arm64"
        pin = f"-vcvars_ver={family}" if family else ""
        command = f'cmd.exe /d /u /s /c ""{setup}" {target} {sdk} {pin} >nul && set"'
        lines = subprocess.check_output(command, stdin=subprocess.DEVNULL).decode("utf-16-le").splitlines()
        env = {
            k.upper(): v for line in lines if "=" in line and not line.startswith("=") for k, v in [line.split("=", 1)]
        }
        compiler = Path(env["VCTOOLSINSTALLDIR"]) / "bin/Hostx64" / arch / "cl.exe"
        require(compiler.is_file(), f"Missing {compiler}")
        return compiler, env
    raise ValueError(f"Missing MSVC {version or 'tools'} or Windows SDK {sdk or 'libraries'} for Win64/{arch}.")


def project_build_environment(platform_name, arch):
    if platform_name != "Win64" or not (os.getenv("UMF_MSVC_VERSION") or os.getenv("UMF_WINDOWS_SDK_VERSION")):
        return None
    compiler, selected = msvc(arch)
    environment = os.environ.copy()
    # vcvarsall accepts a version prefix. UBT requires the selected family or complete version.
    if environment.get("UMF_MSVC_VERSION"):
        environment["UMF_MSVC_VERSION"] = msvc_version(compiler)
    if environment.get("UMF_WINDOWS_SDK_VERSION"):
        environment["UMF_WINDOWS_SDK_VERSION"] = selected["WINDOWSSDKVERSION"].rstrip("\\")
    return environment


def local_package_kind(host: str) -> str:
    """Return the complete authoring target set for the Editor host."""
    require(host in PACKAGE_FOR_HOST, "Use the Windows or macOS Game SDK to package Mods.")
    return PACKAGE_FOR_HOST[host]


def sdk_build_tool(plugin: Path, host: str) -> Path:
    """Locate the build tool already shipped in the SDK's Editor plugin."""
    name = "ModBuildTool.exe" if host == "Win64" else "ModBuildTool"
    tool = plugin / "Binaries/ThirdParty/ModSDKTool" / host / name
    require(tool.is_file(), "The Game SDK's Editor plugin is missing ModBuildTool.")
    return tool


def windows_toolchain_paths(root: Path) -> Path:
    """Locate the SDK's Linux sysroots and check that both Windows compilers ship with them."""
    windows = root / "Windows/bin"
    linux = root / "Linux"
    require(
        all((windows / (triple + "-clang++.exe")).is_file() for triple in WINDOWS_TRIPLES.values()),
        "The Game SDK is missing its x64 or ARM64 Windows compiler.",
    )
    require(
        (linux / "ToolchainVersion.txt").is_file()
        and all((linux / triple / "bin/clang++.exe").is_file() for triple in LINUX_TRIPLES.values()),
        "The Game SDK is missing its x64 or ARM64 UE Linux sysroot.",
    )
    return linux


def xcode_source(file: Path) -> dict[str, str]:
    """Read the pinned HTTPS source for a publisher-authorized Apple Xcode archive."""
    source = read_json(file)
    url = urlsplit(source["url"])
    require(
        url.scheme == "https"
        and url.hostname
        and not (url.username or url.password or url.fragment)
        and re.fullmatch(r"[0-9a-f]{64}", source["sha256"]),
        "The Game SDK has an invalid Xcode download source.",
    )
    return {"url": source["url"], "sha256": source["sha256"]}


def version_parts(version: str) -> tuple[int, ...]:
    parts = tuple(map(int, version.split(".")))
    return parts + (0,) * (4 - len(parts))


def xcode_matches(developer: Path, versions: dict) -> bool:
    info = developer.parent / "Info.plist"
    if not (developer / "usr/bin/xcodebuild").is_file() or not info.is_file():
        return False
    with info.open("rb") as stream:
        value = plistlib.load(stream).get("CFBundleShortVersionString", "")
    match = re.match(r"\d+(?:\.\d+){0,3}", value)
    return bool(
        match
        and version_parts(versions["MinVersion"]) <= version_parts(match[0]) <= version_parts(versions["MaxVersion"])
    )


def download_xcode(source: dict[str, str], destination: Path, versions: dict) -> Path:
    """Expand an Apple-signed XIP into the SDK cache without replacing a system installation."""
    destination.mkdir(parents=True, exist_ok=True)
    app = destination / "Xcode.app"
    if not app.is_dir():
        print("Preparing Xcode from the Game SDK's Apple download source.", flush=True)
        with tempfile.TemporaryDirectory(prefix=".install-", dir=destination) as scratch:
            work = Path(scratch)
            archive = work / "Xcode.xip"
            with urlopen(source["url"], timeout=120) as response, archive.open("xb") as output:
                require(urlsplit(response.geturl()).scheme == "https", "Xcode download must use HTTPS.")
                shutil.copyfileobj(response, output, 1 << 20)
            require(hash_file(archive) == source["sha256"], "The downloaded Xcode archive has the wrong digest.")
            run(["/usr/bin/xip", "--expand", archive], work)
            apps = list(work.glob("Xcode*.app"))
            require(len(apps) == 1 and apps[0].is_dir(), "The Apple archive must contain one Xcode app.")
            require(
                xcode_matches(apps[0] / "Contents/Developer", versions),
                "The Game SDK's Xcode archive does not match this UE build.",
            )
            try:
                apps[0].rename(app)
            except OSError:
                if not app.is_dir():
                    raise
    return app / "Contents/Developer"


def mac_environment(engine: Path, root: Path, work: Path, environment: dict[str, str]) -> dict[str, str]:
    versions = read_json(engine / "Config/Apple/Apple_SDK.json")
    source_file = root / "Xcode.json"
    source = xcode_source(source_file) if source_file.is_file() else None
    cache = Path.home() / "Library/Caches/UnrealModFramework/Xcode"
    paths = []
    if source:
        paths.append(cache / source["sha256"] / "Xcode.app/Contents/Developer")
    if selected := environment.get("DEVELOPER_DIR"):
        path = Path(selected)
        paths.append(path / "Contents/Developer" if path.suffix == ".app" else path)
    selected = subprocess.run(
        ["/usr/bin/xcode-select", "-p"], env=environment, capture_output=True, text=True, timeout=30, check=False
    )
    if selected.returncode == 0 and selected.stdout.strip():
        paths.append(Path(selected.stdout.strip()))
    paths.extend(
        app / "Contents/Developer"
        for directory in (Path("/Applications"), Path.home() / "Applications")
        for app in sorted(directory.glob("Xcode*.app"))
    )
    developer = next((path for path in paths if xcode_matches(path, versions)), None)
    if developer is None:
        require(source, "The Game SDK has no Xcode download source and the matching Editor has no available Xcode.")
        developer = download_xcode(source, cache / source["sha256"], versions)
        require(xcode_matches(developer, versions), "The Game SDK's Xcode archive does not match this UE build.")
    environment["DEVELOPER_DIR"] = str(developer)

    first_launch = subprocess.run(
        ["/usr/bin/xcodebuild", "-checkFirstLaunchStatus"],
        env=environment,
        capture_output=True,
        timeout=120,
        check=False,
    )
    if first_launch.returncode:
        # Only Apple's signed app may be used for the first-launch component installation.
        run(["/usr/bin/codesign", "--verify", "--strict", "-R", "=anchor apple", developer.parent], work, environment)
        run(
            [
                "/usr/bin/osascript",
                "-e",
                "on run argv",
                "-e",
                'do shell script "/usr/bin/env DEVELOPER_DIR=" & quoted form of (item 1 of argv) &'
                ' " /usr/bin/xcodebuild -runFirstLaunch" with administrator privileges',
                "-e",
                "end run",
                developer,
            ],
            work,
            environment,
        )
    metal = subprocess.run(
        ["/usr/bin/xcrun", "--sdk", "macosx", "metal", "-v"],
        env=environment,
        capture_output=True,
        timeout=120,
        check=False,
    )
    if metal.returncode:
        print("Preparing the Apple Metal toolchain.", flush=True)
        run(["/usr/bin/xcodebuild", "-downloadComponent", "metalToolchain"], work, environment)
        run(["/usr/bin/xcrun", "--sdk", "macosx", "metal", "-v"], work, environment)
    return environment


def local_environment(engine: Path, root: Path, work: Path) -> dict[str, str]:
    """Prepare SDK tools for this job without changing the author's global configuration."""
    environment = os.environ.copy()
    dotnet = str(uat(engine)[0].parent)
    environment["DOTNET_ROOT"] = dotnet
    environment["PATH"] = os.pathsep.join((dotnet, environment.get("PATH", os.defpath)))
    if WINDOWS:
        linux = windows_toolchain_paths(root)
        version = read_json(engine / "Config/Linux/Linux_SDK.json")["MainVersion"]
        with (linux / "ToolchainVersion.txt").open(encoding="utf-8-sig") as marker:
            actual = marker.readline().strip()
        require(actual == version, f"The Game SDK has Linux toolchain {actual}, expected UE's {version}.")
        environment.pop("UE_SDKS_ROOT", None)
        environment.pop("LINUX_ROOT", None)
        environment["LINUX_MULTIARCH_ROOT"] = str(linux)
        return environment
    require(MAC, "Use the Windows or macOS Game SDK to package Mods.")
    return mac_environment(engine, root, work, environment)


def mac_minimum(link):
    """Use the linked Game's LC_BUILD_VERSION for extension availability checks."""
    executables = {row["path"] for row in read_json(link)["binaries"] if row["kind"] == "Executable"}
    require(len(executables) == 1, "Expected one linked Mac Game executable.")
    load_commands = subprocess.check_output(
        ["xcrun", "vtool", "-show-build", executables.pop()], text=True, stdin=subprocess.DEVNULL
    )
    versions = re.findall(r"^\s*minos\s+([0-9]+(?:\.[0-9]+){1,2})\s*$", load_commands, re.MULTILINE)
    require(len(versions) == 1, "Expected one macOS deployment version in the linked Game.")
    return versions[0]


def recipe(engine: Path, target: tuple[str, str, str, str], root: Path, environment: dict[str, str]) -> tuple:
    platform_name, arch, _, _ = target
    if platform_name == "Win64":
        compiler = root / "Windows/bin" / (WINDOWS_TRIPLES[arch] + "-clang++.exe")
        flags = []
        link = ["-shared", "-static", "-Wl,--no-undefined"]
    elif platform_name == "Mac":

        def xcrun(*args):
            return subprocess.check_output(
                ["/usr/bin/xcrun", "--sdk", "macosx", *args],
                text=True,
                stdin=subprocess.DEVNULL,
                env=environment,
                timeout=30,
            ).strip()

        compiler = Path(xcrun("--find", "clang++"))
        flags = ["-arch", "x86_64" if arch == "x64" else "arm64", "-isysroot", xcrun("--show-sdk-path")]
        link = [*flags, "-dynamiclib", "-Wl,-undefined,error", "-Wl,-install_name,@rpath/Extension.dylib"]
    else:
        sysroot = Path(environment["LINUX_MULTIARCH_ROOT"]) / LINUX_TRIPLES[arch]
        compiler = sysroot / "bin/clang++.exe"
        lib = sysroot / "lib64"
        headers = sysroot / "include/c++/v1"
        if not (lib / "libc++.a").is_file():
            legacy = engine / "Source/ThirdParty/Unix/LibCxx"
            lib = legacy / "lib/Unix" / sysroot.name
            headers = legacy / "include/c++/v1"
        libraries = [lib / "libc++.a", lib / "libc++abi.a"]
        require(headers.is_dir() and all(p.is_file() for p in libraries), f"Missing target libc++ in {sysroot}")
        flags = [f"--target={sysroot.name}", f"--sysroot={sysroot}"]
        link = [
            *flags,
            "-shared",
            "-fuse-ld=lld",
            "-Wl,-z,defs",
            "-Wl,--exclude-libs,ALL",
            "-nostdlib++",
            *map(str, libraries),
            "-lm",
            "-ldl",
            "-lpthread",
        ]
        flags += ["-nostdinc++", "-isystem", str(headers.parent.parent), "-isystem", str(headers)]
    require(compiler.is_file(), f"Missing native compiler {compiler}")
    return compiler, flags, link


def compile_extension(
    config: dict, spec: tuple[str, str, str, str], source: Path, includes: Path, output: Path, work: Path
) -> None:
    """Compile and inspect an independent C ABI library for one required target."""
    environment = config["environment"]
    compiler, flags, link = recipe(config["engine"], spec, config["toolchains"], environment)
    require((includes / "ModExtensionABI.h").is_file(), "This Game SDK does not expose native extensions.")
    if spec[0] == "Mac":
        minimum = "-mmacosx-version-min=" + config["macMinimum"]
        flags.extend([minimum, "-Werror=unguarded-availability"])
        link.append(minimum)
    generated = work / "NativeGenerated"
    entry, included_sources = generate(source, generated, includes / "GameNativeSDK.h")
    compile_flags = ["-I", includes]
    sources = [
        path
        for path in sorted(source.rglob("*"))
        if path.suffix.lower() in NATIVE_UNITS and path.is_file() and path not in included_sources
    ]
    if entry:
        client = includes.parents[2] / "Source/ModClient.cpp"
        require(client.is_file(), "The Game SDK is missing its native client source.")
        compile_flags.extend(["-I", generated, "-I", source])
        sources.extend([entry, client])
    else:
        declaration = work / "entry.h"
        declaration.write_text(ENTRY, encoding="ascii")
        compile_flags.extend(["-include", declaration])
    for directory in module_include_paths(source / "Source"):
        compile_flags.extend(["-I", directory])
    objects = []
    for path in sources:
        cpp = path.suffix.lower() == ".cpp"
        obj = work / f"{len(objects)}.obj"
        args = [
            "-x",
            "c++" if cpp else "c",
            "-std=c++20" if cpp else "-std=c17",
            "-O2",
            *compile_flags,
            "-c",
            path,
            "-o",
            obj,
        ]
        if spec[0] != "Win64":
            args += ["-fPIC", "-fvisibility=hidden"]
        run([compiler, *flags, *args], work, environment)
        objects.append(obj)
    require(objects, "No native translation units.")
    output.parent.mkdir()
    run([compiler, *objects, *link, "-o", output], work, environment)
    if spec[0] == "Mac":
        run(["/usr/bin/codesign", "--force", "--sign", "-", output], work, environment)
        run(["/usr/bin/codesign", "--verify", "--strict", output], work, environment)
    run([config["mbt"], "inspect-extension", "--file", output, "--platform", spec[0], "--architecture", spec[1]], work)
