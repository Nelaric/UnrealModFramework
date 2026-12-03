# Copyright (c) 2026 Nelaric Contributors
"""Provision released Game stages and reusable fixtures through the production author entry point."""

import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile

from .Automation import editor_command
from .BuildEvidence import require_binary, sha256
from .PackagingV5 import Archive, digest, encode, verify_signature
from .TestContext import expect_equal, not_run, read_json, require, run

BACKENDS = ("Pak", "IoStore")


def inputs(context, backend):
    require(backend in BACKENDS, f"Unknown test release backend {backend}")
    root = Path(os.environ.get("UMF_TEST_PACKAGING_ROOT", context.root / "TestMods/Packages"))
    return (context.root.parent / root).resolve() / backend


def stage_dir(context, backend):
    return context.run_dir / ("PackagedGame" if backend == "Pak" else "IoStoreGame")


def game_executable(context, backend):
    stage = stage_dir(context, backend)
    context.require_stage(stage.name)
    return stage / (stage / "Executable.txt").read_text(encoding="utf-8")


def staged_release(stage):
    records = list(stage.rglob("ModRuntimeRelease.json"))
    require(len(records) == 1, f"Expected one ModRuntimeRelease.json from the Game cook in {stage}: {records}")
    return records[0]


def stage_game(context, backend):
    source = inputs(context, backend) / "Hosts" / context.platform / context.architecture
    if not (source / "Stage").is_dir() or not (source / "AssetRegistry.bin").is_file():
        not_run(f"Missing the {backend} Game stage and its base Asset Registry for {context.platform}/{context.architecture}: {source}")
    native_platform = {"Windows": "Win64", "Linux": "Linux", "Darwin": "Mac"}[platform.system()]
    native_arch = {"x86_64": "x64", "amd64": "x64", "arm64": "arm64", "aarch64": "arm64"}.get(platform.machine().lower())
    if native_platform == "Linux" and native_arch == "arm64":
        native_platform = "LinuxArm64"
    expect_equal((context.platform, context.architecture), (native_platform, native_arch), "Run on the native target")
    src_stage = (source / "Stage").resolve()
    sidecar = staged_release(src_stage)
    release = read_json(sidecar)
    for key, value in {"format": "UMF.GameRelease", "schemaVersion": 2, "targetPlatform": context.platform,
                       "targetArchitecture": context.architecture, "cookConfiguration": context.configuration,
                       "backend": backend, "baseRegistrySha256": sha256(source / "AssetRegistry.bin")}.items():
        expect_equal(release.get(key), value, f"Cooked Game release {key}")
    binaries = sidecar.parent
    if context.platform == "Mac" and binaries.name == "Resources":
        binaries = binaries.parent / "MacOS"
    executable_name = "TestSuite"
    if os.name == "nt":
        executable_name += "arm64.exe" if context.architecture == "arm64" else ".exe"
    executable = binaries / executable_name
    require(executable.is_file() and executable.resolve().is_relative_to(src_stage), f"Missing staged Game: {executable}")
    require_binary(context, executable, "Executable")
    dest = stage_dir(context, backend)
    relative = executable.relative_to(src_stage)
    candidate = None
    if os.environ.get("UMF_TEST_GAME_WORKSPACE"):
        host = context.built_host()
        _, receipt = context.target_receipt(host)
        launch = receipt["Launch"]
        require(launch.startswith("$(ProjectDir)/") and any(
            entry["Type"] == "Executable" and entry["Path"] == launch for entry in receipt["BuildProducts"]),
            "The packaged Game test requires the executable recorded in the candidate's link receipt")
        candidate = context.product(host, launch)
        expect_equal(candidate.name, executable.name, "The candidate and Stage use the same Game executable name")
        require_binary(context, candidate, "Executable")
    shutil.copytree(src_stage, dest, symlinks=True, ignore=shutil.ignore_patterns("Mods", "ModCache", "Saved"))
    if candidate is not None:
        shutil.copy2(candidate, dest / relative)
    (dest / "Executable.txt").write_text(relative.as_posix(), encoding="utf-8")


def author_source(context, backend):
    author = inputs(context, backend) / "Author"
    if not (author / "TestSuite.uproject").is_file():
        not_run(f"Missing the {backend} author project with the published SDK: {author / 'TestSuite.uproject'}")
    return author


def author_resources(project_root):
    resources = project_root / "Plugins/ModDevelopmentSDKEditor/Resources"
    require(all((resources / name).is_file() for name in ("BuildService.json", "SdkContract.json", "Submit.py")),
            f"Missing the publisher's author SDK and pinned BuildService.json: {resources}")
    return resources


def author_project(context, backend):
    context.require_stage("Author-" + backend)
    return context.run_dir / f"Author-{backend}" / "TestSuite.uproject"


def prepare_author(context, backend):
    source = author_source(context, backend)
    author_resources(source)
    output = context.run_dir / f"Author-{backend}"
    shutil.copytree(source, output, symlinks=True, ignore=shutil.ignore_patterns("Saved", "DerivedDataCache"))
    project = output / "TestSuite.uproject"
    descriptor = read_json(project)
    fixtures = context.root / "TestMods/Source"
    mods = sorted(path.parent for path in fixtures.glob("*/*.uplugin"))
    plugins = descriptor.setdefault("Plugins", [])
    require(not any(entry["Name"] in {mod.name for mod in mods} for entry in plugins),
            "The author template already names a TestSuite fixture plugin")
    for mod in mods:
        shutil.copytree(mod, output / "Plugins" / mod.name, ignore=shutil.ignore_patterns(".gitkeep"))
        plugins.append({"Name": mod.name, "Enabled": True})
    for name in ("PythonScriptPlugin", "EditorScriptingUtilities"):
        plugins[:] = [entry for entry in plugins if entry["Name"] != name]
        plugins.append({"Name": name, "Enabled": True})
    project.write_bytes(encode(descriptor))
    marker = output / "Authored.txt"
    command = [editor_command(context), project, "-run=pythonscript", f"-script={fixtures / 'AuthorAssets.py'}",
               "-Unattended", "-NullRHI", "-NoSound", "-NoSplash", "-stdout", "-FullStdOutLogOutput",
               f"-abslog={output / 'Author.log'}", f"-UserDir={output / 'User'}"]
    result = subprocess.run(command, cwd=output, capture_output=True, text=True, encoding="utf-8", errors="replace",
                            env={**os.environ, "UMF_TEST_AUTHORED": str(marker)})
    require(result.returncode == 0 and marker.is_file(), f"Could not author the fixture assets\n{result.stdout[-6000:]}\n"
            f"{result.stderr[-3000:]}")


def package_path(context, backend, name, fresh):
    prefix = "FreshFixture" if fresh else "ModFixture"
    return context.run_dir / f"{prefix}-{backend}-{name}" / f"{name}-1.0.0.mod"


def packaged_fixture(context, name, backend="Pak", *, fresh=False):
    # Ordinary cases see an opaque package path. Only this provider chooses how it is made or reused.
    archive = package_path(context, backend, name, fresh)
    context.require_stage(archive.parent.name)
    require(archive.is_file(), f"Successful preparation did not publish {archive.name}")
    return archive


def verify_package(archive, name, backend, work, service=None):
    parsed = Archive.read(archive)
    releases = parsed.verify_targets()
    manifest = json.loads(parsed.manifest)
    expect_equal((manifest["modId"], manifest["version"], manifest["pluginName"]), (name.lower(), "1.0.0", name),
                 "Published test Mod identity")
    expect_equal({release["backend"] for release in releases.values()}, {backend}, "Published container backend")
    keys = {release["buildPublicKey"] for release in releases.values()}
    require(len(keys) == 1, "The package mixes publishers")
    if service is not None:
        expect_equal(digest(encode(releases)), service["id"], "Published package uses the pinned author release")
        expect_equal({release["sdkContractSha256"] for release in releases.values()}, {service["sdkContractSha256"]},
                     "Every target uses the author SDK contract")
    verify_signature(archive, next(iter(keys)), work / "Signature")
    parsed.verify_payloads()
    return manifest


def author_request(context, backend, name, work, *, extra=None):
    project = author_project(context, backend)
    resources = author_resources(project.parent)
    output = work / f"{name}-1.0.0.mod"
    extensions = project.parent / "Plugins" / name / "Extensions.json"
    request = {"format": "UMF.ModPackageBuildRequest", "schemaVersion": 5, "packageProject": False,
               "pluginName": name, "modVersion": "1.0.0", "extensionsFile": str(extensions) if extensions.is_file() else "",
               "outputFile": str(output), "timeoutMinutes": 300}
    request.update(extra or {})
    work.mkdir()
    (work / "Request.json").write_bytes(encode(request))
    args = [editor_command(context), project, "-run=ModPackage", f"-Request={work / 'Request.json'}", "-Unattended",
            "-NullRHI", "-NoSound", "-NoSplash", "-stdout", "-FullStdOutLogOutput", f"-UserDir={work / 'User'}",
            f"-abslog={work / 'Editor.log'}"]
    log = work / "Process.log"
    with log.open("wb") as stream:
        process = subprocess.run(args, cwd=project.parent, stdout=stream, stderr=subprocess.STDOUT)
    require((work / "Result.json").is_file(),
            f"ModPackage exited with {process.returncode} without a result\n{log.read_text(errors='replace')[-6000:]}")
    return process.returncode, read_json(work / "Result.json"), output, read_json(resources / "BuildService.json")


def clean_author_environment(context):
    tools = []
    for name in ("cl", "clang", "clang++", "gcc", "g++", "msbuild"):
        if (tool := shutil.which(name)) and not (platform.system() == "Darwin" and Path(tool).parent == Path("/usr/bin")):
            tools.append(name)
    if os.name == "nt":
        vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
        if vswhere.is_file():
            for component in ("x86.x64", "ARM64"):
                result = run([vswhere, "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools." + component,
                              "-property", "installationPath"])
                require(result.returncode == 0, f"Cannot inventory the Windows compiler: {result.stdout}")
                if result.stdout.strip():
                    tools.append("MSVC " + component)
    elif platform.system() == "Darwin" and shutil.which("xcode-select"):
        if run(["xcode-select", "-p"]).returncode == 0:
            tools.append("Xcode command-line tools")
    if os.environ.get("LINUX_MULTIARCH_ROOT") or os.environ.get("UE_SDKS_ROOT") or any(
        (context.engine() / "Extras/ThirdPartyNotUE/SDKs").glob("*/Linux_x64/*/*/bin/clang++*")
    ):
        tools.append("UE platform SDK")
    if tools:
        not_run(f"The clean-author acceptance case requires a provisioned author image without target toolchains: {tools}")


def fixture_fingerprint(context, name):
    root = context.root / "TestMods/Source"
    files = [root / "AuthorAssets.py", *(path for path in (root / name).rglob("*") if path.is_file())]
    return digest(encode({path.relative_to(root).as_posix(): sha256(path) for path in files}))


def retain_package(context, archive, backend, name):
    if not (directory := os.environ.get("UMF_TEST_PACKAGING_RESULTS")):
        return
    target = Path(directory).resolve() / backend / "Mods" / archive.name
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".fixture-", dir=target.parent) as temporary:
        incoming = Path(temporary) / archive.name
        shutil.copy2(archive, incoming)
        evidence = incoming.with_suffix(".json")
        evidence.write_bytes(encode({"archiveSha256": sha256(incoming), "fixtureSourceSha256": fixture_fingerprint(context, name)}))
        for path in (incoming, evidence):
            published = target.with_suffix(path.suffix)
            try:
                os.link(path, published)
            except FileExistsError:
                expect_equal(sha256(published), sha256(path), f"Refuse different fixture evidence at {published}")


def prepare_mod(context, backend, name, fresh):
    output = package_path(context, backend, name, fresh)
    root = inputs(context, backend)
    prebuilt = root / "PrebuiltMods" / output.name
    if not fresh and prebuilt.is_file():
        evidence = read_json(prebuilt.parent / "Assets.json")
        output.parent.mkdir()
        shutil.copy2(prebuilt, output)
        expect_equal(sha256(output), evidence.get(output.name), "Published fixture whole-archive digest")
        verify_package(output, name, backend, output.parent)
        return
    cached = root / "Mods" / output.name
    if not fresh and cached.is_file():
        evidence = read_json(cached.with_suffix(".json"))
        expect_equal(evidence.get("fixtureSourceSha256"), fixture_fingerprint(context, name), "Cached fixture source identity")
        output.parent.mkdir()
        shutil.copy2(cached, output)
        expect_equal(sha256(output), evidence.get("archiveSha256"), "Cached whole-archive digest")
        verify_package(output, name, backend, output.parent)
        return
    if fresh:
        author_source(context, backend)
        clean_author_environment(context)
    code, result, archive, service = author_request(context, backend, name, output.parent)
    expect_equal((code, result.get("status")), (0, "Packaged"), f"Standard author packaging result for {name}: {result}")
    expect_equal(Path(result["artifact"]).resolve(), archive.resolve(), "Published package location")
    expect_equal((result["sha256"], result["size"]), (sha256(archive), archive.stat().st_size), "Published bytes")
    manifest = verify_package(archive, name, backend, output.parent, service)
    expect_equal(manifest["native"], name in {"ModA", "ModB", "ModC"}, "Native source generated a native payload")
    if name in {"Provider", "Consumer"}:
        expect_equal(manifest["lifecycleClasses"], [f"/{name}/BP_Lifecycle.BP_Lifecycle_C"], "Authored Blueprint lifecycle")
    if not fresh:
        retain_package(context, archive, backend, name)
