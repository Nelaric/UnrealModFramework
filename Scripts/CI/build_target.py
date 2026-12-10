# Copyright (c) 2026 Nelaric Contributors
"""Install the locked engine SDK and run one independent TestSuite build."""

from __future__ import annotations

import io
import json
import os
import platform
import shutil
import stat
import subprocess
import sys
from pathlib import Path
from zipfile import BadZipFile, ZipFile

from development import (
    EDITOR_PLATFORMS,
    ENGINE_CONFIGURATION,
    ENGINE_VERSION,
    PLATFORMS,
    UMFCI_REPOSITORY,
    api,
    engine_release_tag,
    engine_run,
    json_object,
    open_api,
    output,
    require,
    verify_checkout,
    write_json,
)
from editor_test_inputs import ARTIFACT_DIRECTORY, FIXTURE_DIRECTORY, EditorTestInputs
from native_ubt import UBT_PATCH, UBT_SOURCE_ASSET, build_ubt, install_ubt_sources
from testsuite_handoff import TestSuiteHandoff, wait_for_editor_artifact

UMFCI_API = f"/repos/{UMFCI_REPOSITORY}"
SDK_ARCHITECTURES = {"x64": "x86_64", "arm64": "ARM64"}
MAX_SDK_BYTES = 5_000_000_000
EXE = ".exe" if os.name == "nt" else ""


def resolve_sdk_release(tag, token):
    require(token, "Set the read-only UMFCI_READ_TOKEN in the development-engine environment")
    require(api(UMFCI_API, token)["private"] is True, "The UMFCI SDK must come from a private repository")
    release = api(f"{UMFCI_API}/releases/tags/{tag}", token)
    require(
        release["tag_name"] == tag
        and release.get("immutable") is True
        and release["published_at"]
        and not release["draft"]
        and not release["prerelease"],
        f"UMFCI {tag} must be a published, immutable SDK release",
    )
    assets = {asset["name"]: asset for asset in release["assets"]}
    record = {"id": release["id"], "assets": {name: asset["id"] for name, asset in assets.items()}}
    if source := assets.get(UBT_SOURCE_ASSET):
        record["ubt-source"] = {key: source[key] for key in ("digest", "size")}
    return record


def sdk_package(index, tag, slug):
    require(
        (index["schema_version"], index["release"], index["ue_version"]) == (1, tag, ENGINE_VERSION),
        f"UMFCI {tag} has an incompatible release index",
    )
    packages = [package for package in index["packages"] if package["target"] == slug]
    require(len(packages) == 1, f"UMFCI {tag} must contain exactly one SDK for {slug}")
    return packages[0]


class TestSuiteBuild:
    def __init__(self, source, sdk, work, ubt_platform, architecture, target_type, environment):
        self.source = source
        self.engine = sdk / "Engine"
        self.work = work
        self.ubt_platform = ubt_platform
        self.architecture = architecture
        self.target_type = target_type
        self.target = "TestSuiteEditor" if target_type == "Editor" else "TestSuite"
        self.configuration = ENGINE_CONFIGURATION
        self.suite = source / "TestSuite"
        self.project = self.suite / "TestSuite.uproject"
        self.plugin = self.suite / "Plugins/ModRuntime"
        self.environment = {
            **environment,
            "UMF_SDK": str(sdk),
            "UMF_UBT_PLATFORM": ubt_platform,
            "UMF_UBT_ARCHITECTURE": architecture,
            "UMF_CONFIGURATION": self.configuration,
            "UMF_NATIVE_TOOLS_READY": "1",
        }

    @property
    def variant(self):
        return Path(self.target, self.ubt_platform, self.configuration, self.architecture)

    @property
    def mbt(self):
        tools = self.plugin / "Tools/build"
        unified = tools / "ModTool" / f"ModTool{EXE}"
        return unified if unified.is_file() else tools / "ModBuildTool" / f"ModBuildTool{EXE}"

    def mbt_command(self, *arguments):
        executable = self.mbt
        return [executable, "build", *arguments] if executable.stem == "ModTool" else [executable, *arguments]

    def run_ubt(self, *options, project=None, environment=None):
        project = self.project if project is None else project
        require(project.is_file() and self.mbt.is_file(), "Install the TestSuite ModRuntime distribution first")
        environment = {**self.environment, **(environment or {})}
        ubt = self.engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll"
        dotnet = Path(environment["DOTNET_ROOT"]) / f"dotnet{EXE}"
        require(ubt.is_file() and dotnet.is_file(), "The SDK is missing UnrealBuildTool or the selected .NET runtime")
        arguments = [
            self.target,
            self.ubt_platform,
            self.configuration,
            f"-Project={project}",
            f"-Architecture={self.architecture}",
            "-WaitMutex",
            "-NoEngineChanges",
            "-NoHotReloadFromIDE",
            "-NoUBA",
            "-NoUBALocal",
            "-MaxParallelActions=4",
        ]
        if self.ubt_platform in {"Linux", "LinuxArm64"}:
            arguments.append("-NoDumpSyms")
        if self.ubt_platform == "Win64":
            for name, flag in (
                ("UMF_MSVC_VERSION", "CompilerVersion"),
                ("UMF_WINDOWS_SDK_VERSION", "WindowsSDKVersion"),
            ):
                if value := environment.get(name):
                    arguments.append(f"-{flag}={value}")
        subprocess.run([dotnet, ubt, *arguments, *options], cwd=self.engine / "Source", env=environment, check=True)

    def build(self):
        options = [f"-Log={self.work / 'build.log'}"]
        if self.target_type == "Game":
            # The native Game host consumes verified Editor metadata during resume.
            options.append("-UmfPrepareGame")
        self.run_ubt(*options)

    def header_doc_report(self):
        variant = Path("Intermediate/ModTools/ModHeaderTool/HostTargets") / self.variant / "GenerationRequest.json"
        staged_host = self.work / "test-run/Host"
        project = staged_host if (staged_host / variant).is_file() else self.suite
        tool = self.mbt
        if tool.stem == "ModBuildTool":
            tool = tool.parent.parent / "ModHeaderTool" / f"ModHeaderTool{EXE}"
        report = self.work / "header-docs.json"
        subprocess.run(
            [
                sys.executable,
                self.source / "Scripts/report_header_docs.py",
                tool,
                project / variant,
                project / "Plugins/ModRuntime",
                report,
            ],
            cwd=self.source,
            env=self.environment,
            check=True,
        )
        output("path", report.as_posix())

    def test(self):
        script = self.suite / f"Run{self.target_type}Test.py"
        self.environment["_UMF_TEST_REPORT"] = str(self.work.parent / "umf-test-counts.json")
        if self.target_type == "Game":
            self.environment["UMF_TEST_PACKAGING_ROOT"] = str(self.work / FIXTURE_DIRECTORY / "Packages")
        if self.target_type == "Game" and (record := self.work / "game-host.json").is_file():
            self.environment["UMF_TEST_GAME_WORKSPACE"] = json_object(record)["workspace"]
        subprocess.run([sys.executable, script], cwd=self.source, env=self.environment, check=True)

    def receipt(self):
        directory = self.suite / "Binaries" / self.ubt_platform
        stem = f"{self.target}-{self.ubt_platform}-{self.configuration}"
        identity = {
            "TargetName": self.target,
            "Platform": self.ubt_platform,
            "Architecture": self.architecture,
            "Configuration": self.configuration,
            "TargetType": self.target_type,
        }
        for name in (self.target, f"{stem}{self.architecture}", stem):
            path = directory / f"{name}.target"
            if not path.is_file():
                continue
            document = json_object(path)
            if all(document.get(key) == value for key, value in identity.items()):
                require(
                    (path.parent / document["Project"]).resolve() == self.project,
                    "UBT target receipt belongs to a different project",
                )
                require("ModRuntime" in document["BuildPlugins"], "UBT receipt is missing the ModRuntime plugin")
                return path, document
        raise ValueError(
            f"Missing the UBT receipt for {self.target}/{self.ubt_platform}/{self.architecture}/{self.configuration}"
        )

    def product(self, value):
        for variable, root in (("$(ProjectDir)/", self.suite), ("$(EngineDir)/", self.engine)):
            if value.startswith(variable):
                path = (root / value.removeprefix(variable)).resolve(strict=True)
                require(
                    path.is_relative_to(root) and path.is_file() and path.stat().st_size > 0,
                    f"Invalid UBT build product: {value}",
                )
                return path
        raise ValueError(f"Unexpected UBT build product path: {value}")

    def verify_exporter(self):
        directory = self.suite / "Intermediate/Build" / self.ubt_platform
        manifests = sorted(directory.rglob(f"{self.target}.uhtmanifest"))
        require(len(manifests) == 1, f"Expected one UHT manifest for {self.target} under {directory}")
        manifest = json_object(manifests[0])
        require(manifest["TargetName"] == self.target, "UHT manifest belongs to a different target")
        exporters = [
            Path(entry).resolve() for entry in manifest["UhtPlugins"] if Path(entry).name == "ModRuntime.Uht.dll"
        ]
        require(
            len(exporters) == 1 and exporters[0].is_relative_to(self.plugin) and exporters[0].is_file(),
            "UHT did not register the exporter from the installed ModRuntime plugin",
        )

    def inspect_binary(self, path, kind):
        subprocess.run(
            self.mbt_command(
                "inspect-binary",
                "--file",
                path,
                "--platform",
                self.ubt_platform,
                "--architecture",
                SDK_ARCHITECTURES[self.architecture],
                "--kind",
                kind,
            ),
            cwd=self.source,
            env=self.environment,
            check=True,
        )

    def verify_game(self, receipt_path, receipt):
        launch = receipt["Launch"]
        require(
            launch.startswith("$(ProjectDir)/")
            and any(item["Path"] == launch and item["Type"] == "Executable" for item in receipt["BuildProducts"]),
            "UBT did not record the Game executable as a project build product",
        )
        self.inspect_binary(self.product(launch), "Executable")

        graph_path = self.work / "game-modules.json"
        self.run_ubt("-Mode=JsonExport", f"-OutputFile={graph_path}", f"-Log={self.work / 'game-target.log'}")
        modules = json_object(graph_path)["Modules"]
        descriptor = json_object(self.plugin / "ModRuntime.uplugin")
        editor_modules = {"UnrealEd"} | {
            module["Name"]
            for module in descriptor["Modules"]
            if module["Type"] in {"Editor", "EditorNoCommandlet", "UncookedOnly"}
        }
        require({"Infrastructure", "ModLoader"} <= modules.keys(), "UBT graph is missing TestSuite Game modules")
        unexpected = sorted(editor_modules.intersection(modules))
        require(not unexpected, f"Editor-only modules in Game: {', '.join(unexpected)}")

        variant = self.suite / "Intermediate/ModTools/ModHeaderTool/HostTargets"
        variant /= self.variant
        rules = json_object(variant / "Target.json")["target"]
        require(rules["linkType"] == "Monolithic", "Expected a monolithic Development Game target")
        watch = variant / "watch.json"
        if watch.is_file():
            subprocess.run(
                self.mbt_command("finalize-ue-target", "--contexts", watch, "--ue-target-receipt", receipt_path),
                cwd=self.source,
                env=self.environment,
                check=True,
            )
        else:
            require(not (variant / "host-link.json").exists(), "Unassociated host link receipt in the Game build")

    def verify(self):
        receipt_path, receipt = self.receipt()
        self.verify_exporter()
        if self.target_type == "Game":
            self.verify_game(receipt_path, receipt)
        else:
            self.product(receipt["Launch"])
            modules = [
                item["Path"]
                for item in receipt["BuildProducts"]
                if item["Type"] == "DynamicLibrary"
                and item["Path"].startswith("$(ProjectDir)/")
                and Path(item["Path"]).stem.endswith("-Infrastructure")
            ]
            require(len(modules) == 1, "UBT did not record the TestSuite Editor module binary")
            self.inspect_binary(self.product(modules[0]), "DynamicLibrary")
        print(f"Verified {self.target} {self.ubt_platform} {self.architecture} {self.configuration}.")


class Target:
    def __init__(self):
        require(engine_run(), "Engine SDK operations require an authorized Development run")
        self.candidate = json.loads(os.environ["CI_IDENTITY"])
        require(
            self.candidate["engine"] and self.candidate["commit"] == os.environ["GITHUB_SHA"],
            "Candidate does not match the approved engine build",
        )
        self.slug = os.environ["CI_TARGET"]
        self.key, profile = self.slug.rsplit("-", 1)
        require(
            profile == "game" or (profile == "editor" and self.key in EDITOR_PLATFORMS),
            f"Unsupported Development target: {self.slug}",
        )
        self.target_type = profile.title()
        self.release_tag = engine_release_tag()
        _, _, _, self.architecture, self.ubt_platform = PLATFORMS[self.key]
        self.source = Path("source").resolve()
        self.installer = Path("umfci").resolve()
        self.work = Path(os.environ["RUNNER_TEMP"]).resolve() / "umf-development"
        self.sdk = self.work / "sdk"
        self.release_record = self.work / "sdk-release.json"
        self.sdk_manifest = self.work / "sdk-manifest.json"

    def configure(self):
        verify_checkout(self.source, self.candidate)
        _, runner, host, arch, _ = PLATFORMS[self.key]
        native = {"amd64": "x64", "x86_64": "x64", "aarch64": "arm64", "arm64": "arm64"}
        require(
            runner == os.environ["CI_RUNNER"]
            and host == platform.system()
            and arch == native.get(platform.machine().lower())
            and arch == os.environ["RUNNER_ARCH"].lower(),
            "Runner OS, label or process architecture differs from the native target",
        )
        output("verified", "true")
        output("target-type", self.target_type)
        release = resolve_sdk_release(self.release_tag, os.environ.get("GH_TOKEN", ""))
        self.work.mkdir()
        write_json(self.release_record, release)
        print(f"Resolved UMFCI {self.release_tag} (release {release['id']}) for {self.slug}.")
        output("installer-ref", f"refs/tags/{self.release_tag}")
        output("metadata-path", (self.work / "metadata").as_posix())
        output("test-inputs-path", (self.work / ARTIFACT_DIRECTORY).as_posix())
        output("checkpoint-path", (self.work / "checkpoint").as_posix())

    def installer_target(self, slug):
        sys.path.insert(0, str(self.installer / "Scripts"))
        from targets import select

        target = select(slug)
        target.require_native_host()
        require(target.runner == os.environ["CI_RUNNER"], "Runner label differs from the UMFCI release")
        return target

    def install_sdk(self, slug, destination):
        token = os.environ.pop("GH_TOKEN")
        os.environ.pop("GITHUB_TOKEN", None)
        release = json_object(self.release_record)
        assets = release["assets"]
        target = self.installer_target(slug)
        from install import install, metadata

        def open_release_asset(name):
            require(name in assets, f"UMFCI {self.release_tag} is missing {name}")
            return open_api(
                f"{UMFCI_API}/releases/assets/{assets[name]}", token, accept="application/octet-stream", timeout=60
            )

        bundle = metadata(open_release_asset, f"{self.release_tag}-metadata.zip")
        with ZipFile(io.BytesIO(bundle)) as archive:
            index = json.loads(metadata(archive.open, "release-index.json"))
            package = sdk_package(index, self.release_tag, slug)
            recipe = package["recipe"]
            require(
                package["tag"] == target.tag(recipe) and package["original_archive"] == "engine.tar.zst",
                f"UMFCI {self.release_tag} has incompatible package metadata for {slug}",
            )

            def open_install_asset(name):
                if name == package["original_archive"]:
                    return open_release_asset(package["archive"])
                return archive.open(f"{package['tag']}/{name}")

            manifest, _ = install(open_install_asset, target, recipe, destination)
        self.verify_sdk(destination)
        if (self.source / UBT_PATCH).is_file():
            asset = release.get("ubt-source")
            require(asset, "The UMFCI release does not provide the matching UBT sources")
            with open_release_asset(UBT_SOURCE_ASSET) as source:
                install_ubt_sources(destination, source, asset)
        return manifest

    def install(self):
        write_json(self.sdk_manifest, self.install_sdk(self.slug, self.sdk))

    def verify_sdk(self, sdk):
        version = json_object(sdk / "Engine/Build/Build.version")
        actual = ".".join(str(version[field]) for field in ("MajorVersion", "MinorVersion", "PatchVersion"))
        require(actual == ENGINE_VERSION, "Installed SDK reports a different Unreal version")
        file_stats = (path.lstat() for path in sdk.rglob("*"))
        size = sum(info.st_size for info in file_stats if stat.S_ISREG(info.st_mode))
        require(0 < size <= MAX_SDK_BYTES, f"Installed SDK is outside the byte limit: {size}")

    def toolchain(self):
        target = self.installer_target(self.slug)
        from platforms import configure

        toolchain, _ = configure(target, self.work)
        manifest = json_object(self.sdk_manifest)
        sdk_toolchain = manifest["toolchain"]
        dotnet_bin = shutil.which("dotnet")
        require(dotnet_bin, "The UMFCI .NET SDK is not installed")
        dotnet = Path(dotnet_bin).resolve()
        require(
            subprocess.check_output([dotnet, "--version"], cwd=self.installer, text=True).strip()
            == manifest["dotnet_sdk_version"],
            "Active .NET SDK differs from the UMFCI SDK manifest",
        )
        names = ("LINUX_MULTIARCH_ROOT", "DEVELOPER_DIR")
        environment = {key: os.environ[key] for key in names if key in os.environ}
        if self.key.startswith("windows-"):
            actual = tuple(map(int, toolchain["compiler"].split(".")))
            minimum = tuple(map(int, sdk_toolchain["compiler"].split(".")))
            require(
                actual >= minimum and all(toolchain[key] == sdk_toolchain[key] for key in ("compiler_family", "sdk")),
                "Windows compiler family, version or Windows SDK is incompatible with the UMFCI SDK",
            )
            environment.update(UMF_MSVC_VERSION=toolchain["compiler"], UMF_WINDOWS_SDK_VERSION=toolchain["sdk"])
        else:
            require(toolchain == sdk_toolchain, "Native toolchain differs from the UMFCI SDK manifest")
        environment.update(DOTNET_ROOT=str(dotnet.parent), UE_USE_SYSTEM_DOTNET="1")
        write_json(self.work / "toolchain.json", toolchain)
        write_json(self.work / "toolchain-env.json", environment)

    def environment(self, for_tests=False):
        path = self.work / "toolchain-env.json"
        toolchain = (
            {} if for_tests and os.environ.get("UMF_TEST_TOOLCHAIN", "success") != "success" else json_object(path)
        )
        environment = {**os.environ, **toolchain}
        for token in ("GH_TOKEN", "GITHUB_TOKEN", "PUBLIC_READ_TOKEN", "SDK_TOKEN", "ACTIONS_READ_TOKEN"):
            environment.pop(token, None)
        return environment

    def setup(self):
        arguments = [self.source / ("Setup.bat" if os.name == "nt" else "Setup.sh"), "--jobs", "4"]
        if os.name != "nt":
            arguments.insert(0, "sh")
        subprocess.run(arguments, cwd=self.source, env=self.environment(), check=True)

    def prepare_ubt(self):
        environment = self.environment()
        dotnet = Path(environment["DOTNET_ROOT"]) / f"dotnet{EXE}"
        build_ubt(self.source, self.sdk, self.installer, dotnet, environment)

    def install_plugin(self):
        subprocess.run(
            [sys.executable, self.source / "Setup/ConfigureTestSuite.py"],
            cwd=self.source,
            env=self.environment(),
            check=True,
        )

    def step(self, name):
        steps = {
            "configure": self.configure,
            "install": self.install,
            "toolchain": self.toolchain,
            "prepare-ubt": self.prepare_ubt,
            "setup": self.setup,
            "install-plugin": self.install_plugin,
        }
        if name in steps:
            steps[name]()
            return
        if name in ("wait-metadata", "wait-test-inputs"):
            wait_for_editor_artifact(self.candidate["commit"], self.key, name.removeprefix("wait-"))
            return
        build = TestSuiteBuild(
            self.source,
            self.sdk,
            self.work,
            self.ubt_platform,
            self.architecture,
            self.target_type,
            self.environment(for_tests=name == "test"),
        )
        if name in ("export-metadata", "prepare-game", "resume-game", "export-test-inputs", "restore-test-inputs"):
            handoff = TestSuiteHandoff(
                build,
                self.key,
                self.candidate["commit"],
                json_object(self.release_record)["id"],
                json_object(self.sdk_manifest)["epic_upstream_commit"],
            )
            if name == "export-test-inputs":
                pin = json_object(self.source / ".github/test-mod-release.json")
                EditorTestInputs(handoff).export(pin)
            elif name == "restore-test-inputs":
                EditorTestInputs(handoff).restore()
            else:
                {
                    "export-metadata": handoff.export_metadata,
                    "prepare-game": handoff.prepare_game,
                    "resume-game": handoff.resume_game,
                }[name]()
        else:
            {
                "build": build.build,
                "verify": build.verify,
                "header-doc-report": build.header_doc_report,
                "test": build.test,
            }[name]()


if __name__ == "__main__":
    try:
        Target().step(sys.argv[1])
    except (BadZipFile, KeyError, OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
