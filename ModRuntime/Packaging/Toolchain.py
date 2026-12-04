# Copyright (c) 2026 Nelaric Contributors
"""Licensed worker tools. No build flags, executables or build scripts come from the Mod."""

import os
import platform
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from Submit import hash_file, read_json, require

WINDOWS = os.name == "nt"
MAC = sys.platform == "darwin"
HOST = "Win64" if WINDOWS else "Mac" if MAC else "Linux"
CPU = "arm64" if platform.machine().lower() in ("arm64", "aarch64") else "x64"
HEADLESS = ["-skipminspeccheck", "-buildmachine", "-notracethreading"] if MAC else []
ENTRY = """#include "ModExtensionABI.h"
#ifdef __cplusplus
extern "C"
#endif
UMF_EXTENSION_EXPORT uint32_t UMF_EXTENSION_CALL UMF_RegisterExtensionsV1(
    const UMF_ExtensionHostV1*, uint64_t, UMF_ExtensionSessionV1*);
"""


def run(args, cwd, environment=None):
    """Keep the wire stream binary. Preserve the failing command and tool diagnostics."""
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


def editor_environment(engine, project):
    if HOST != "Linux":
        return None
    binaries = Path("Binaries/Linux")
    project_root = project.parent
    roots = [engine, project_root]
    roots.extend(descriptor.parent for descriptor in sorted((project_root / "Plugins").rglob("*.uplugin")))
    libraries = [str(root / binaries) for root in roots if (root / binaries).is_dir()]
    environment = os.environ.copy()
    if previous := environment.get("LD_LIBRARY_PATH"):
        libraries.append(previous)
    environment["LD_LIBRARY_PATH"] = os.pathsep.join(libraries)
    return environment


def cook(engine, project, stage, game, extra):
    args = [
        *uat(engine),
        "BuildCookRun",
        "-nop4",
        "-unattended",
        "-utf8output",
        "-nocompile",
        "-nocompileeditor",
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
    run([*args, *extra], project.parent, editor_environment(engine, project))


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


def linux_root(engine, arch):
    triple = "x86_64-unknown-linux-gnu" if arch == "x64" else "aarch64-unknown-linux-gnueabi"
    version = read_json(engine / "Config/Linux/Linux_SDK.json")["MainVersion"]
    root = os.getenv("LINUX_MULTIARCH_ROOT")
    if not root:
        root = (
            engine / "Extras/ThirdPartyNotUE/SDKs" / ("HostWin64" if WINDOWS else "HostLinux") / "Linux_x64" / version
        )
    sysroot = Path(root).resolve() / triple
    require(sysroot.is_dir(), f"Missing UE {version} target sysroot {sysroot}")
    return sysroot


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


def recipe(engine, target):
    platform_name, arch, _, _ = target
    env = os.environ.copy()
    if platform_name == "Win64":
        require(WINDOWS and CPU == "x64", "Use an x64 Windows build host for MSVC.")
        compiler, env = msvc(arch)
        flags = ["/nologo", "/utf-8", "/O2", "/MT"]
        link = ["/LD", "/MT"]
    elif platform_name == "Mac":
        require(MAC, "A licensed Apple build host with Xcode and Metal is required.")

        def xcrun(*args):
            return subprocess.check_output(
                ["xcrun", "--sdk", "macosx", *args], text=True, stdin=subprocess.DEVNULL
            ).strip()

        xcrun("--find", "metal")
        compiler = Path(xcrun("--find", "clang++"))
        flags = ["-arch", "x86_64" if arch == "x64" else "arm64", "-isysroot", xcrun("--show-sdk-path")]
        link = [*flags, "-dynamiclib", "-Wl,-undefined,error", "-Wl,-install_name,@rpath/Extension.dylib"]
    else:
        require(not MAC and CPU == "x64", "Use a Windows or Linux x64 host with the UE Linux toolchain.")
        root = linux_root(engine, arch)
        compiler = root / "bin" / ("clang++.exe" if WINDOWS else "clang++")
        lib = root / "lib64"
        headers = root / "include/c++/v1"
        if not (lib / "libc++.a").exists():
            legacy = engine / "Source/ThirdParty/Unix/LibCxx"
            lib = legacy / "lib/Unix" / root.name
            headers = legacy / "include/c++/v1"
        libraries = [lib / "libc++.a", lib / "libc++abi.a"]
        require(headers.is_dir() and all(p.is_file() for p in libraries), f"Missing target libc++ in {root}")
        flags = [f"--target={root.name}", f"--sysroot={root}"]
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
    return compiler, env, flags, link


def compile_extension(config, spec, source, includes, output, work):
    compiler, env, flags, link = recipe(Path(config["engine"]), spec)
    require(hash_file(compiler) == config["compilerHash"], "The published native compiler changed.")
    require((includes / "ModExtensionABI.h").is_file(), "This Game SDK does not expose native extensions.")
    if spec[0] == "Mac":
        minimum = "-mmacosx-version-min=" + config["macMinimum"]
        flags.extend([minimum, "-Werror=unguarded-availability"])
        link.append(minimum)
    declaration = work / "entry.h"
    declaration.write_text(ENTRY, encoding="ascii")
    objects = []
    for path in sorted(source.rglob("*")):
        if path.suffix.lower() not in {".cpp", ".c"} or not path.is_file():
            continue
        cpp = path.suffix.lower() == ".cpp"
        obj = work / f"{len(objects)}.obj"
        if spec[0] == "Win64":
            lang = ["/TP", "/std:c++20", "/EHsc"] if cpp else ["/TC", "/std:c17"]
            args = [*lang, "/I" + str(includes), "/FI" + str(declaration), "/c", path, "/Fo" + str(obj)]
        else:
            args = [
                "-x",
                "c++" if cpp else "c",
                "-std=c++20" if cpp else "-std=c17",
                "-fPIC",
                "-O2",
                "-fvisibility=hidden",
                "-I",
                includes,
                "-include",
                declaration,
                "-c",
                path,
                "-o",
                obj,
            ]
        run([compiler, *flags, *args], work, env)
        objects.append(obj)
    require(objects, "No native translation units.")
    output.parent.mkdir()
    if spec[0] == "Win64":
        args = [*link, *objects, "/link", f"/OUT:{output}", "/IMPLIB:Extension.lib"]
    else:
        args = [*objects, *link, "-o", output]
    run([compiler, *args], work, env)
    if spec[0] == "Mac":
        run(["codesign", "--force", "--sign", "-", output], work)
        run(["codesign", "--verify", "--strict", output], work)
    run([config["mbt"], "inspect-extension", "--file", output, "--platform", spec[0], "--architecture", spec[1]], work)
