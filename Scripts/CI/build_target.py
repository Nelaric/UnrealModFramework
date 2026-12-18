# Copyright (c) 2026 Nelaric Contributors
"""Install one host engine and build an independent Editor or packaged Game."""

from __future__ import annotations

import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path
from zipfile import BadZipFile

from build_matrix import EDITORS, GAMES
from check import engine_run
from common import (
    ENGINE_CONFIGURATION,
    ENGINE_VERSION,
    candidate_from_event,
    engine_release_tag,
    json_object,
    output,
    require,
    verify_checkout,
    write_json,
)
from native_ubt import build_ubt

EXE = ".exe" if os.name == "nt" else ""
PLUGINS = ("ModFramework", "ModExtensions_Distribution")


class UnrealBuild:
    def __init__(self, job, project, platform, architecture, target_type, *, for_tests=False):
        self.source = job.source
        self.engine = job.sdk / "Engine"
        self.work = job.work
        self.ubt_platform = platform
        self.architecture = architecture
        self.target_type = target_type
        self.target = project.stem + ("Editor" if target_type == "Editor" else "")
        self.configuration = ENGINE_CONFIGURATION
        self.suite = project.parent
        self.project = project
        self.plugin = self.suite / "Plugins/ModFramework" if job.game else self.source / "UnrealPlugins/ModFramework"
        self.environment = {
            **job.environment(for_tests=for_tests),
            "UMF_SDK": str(job.sdk),
            "UMF_UBT_PLATFORM": platform,
            "UMF_UBT_ARCHITECTURE": architecture,
            "UMF_CONFIGURATION": self.configuration,
            "UMF_NATIVE_TOOLS_READY": "1",
        }
        # UBT metadata exports and the Mod packager's nested DLC cook launch their own editors.
        if not for_tests:
            editor_args = "UE-CmdLineArgs" if os.name == "nt" else "UE_CmdLineArgs"
            self.environment[editor_args] = f"{self.environment.get(editor_args, '')} -NullRHI -NoShaderCompile".strip()

    @property
    def variant(self):
        return Path(self.target, self.ubt_platform, self.configuration, self.architecture)

    @property
    def modtool(self):
        return self.plugin / "Tools/build/ModTool" / f"ModTool{EXE}"

    def modtool_build(self, command, *options):
        return [self.modtool, "build", command, *options]

    def run_ubt(self, *options, project=None, environment=None):
        project = self.project if project is None else project
        require(project.is_file() and self.modtool.is_file(), "Prepare the host project and build ModTool first")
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
        if self.ubt_platform == "Linux":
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
        log = f"-Log={self.work / 'logs' / (self.target + '.log')}"
        if self.ubt_platform == "IOS":
            # UE's post-link step invokes xcodebuild to produce the device app.
            settings = Path(__file__).resolve().parent / "Game/UnsignedIOS.xcconfig"
            self.run_ubt(log, "-SkipDeploy", environment={"XCODE_XCCONFIG_FILE": str(settings.resolve(strict=True))})
        else:
            self.run_ubt(log)

    def header_doc_report(self):
        variant = Path("Intermediate/ModTools/ModHeaderTool/HostTargets") / self.variant / "GenerationRequest.json"
        staged_host = self.work / "test-run/Host"
        project = staged_host if (staged_host / variant).is_file() else self.suite
        report = self.work / "header-docs.json"
        subprocess.run(
            [
                sys.executable,
                self.source / "Scripts/report_header_docs.py",
                project / variant,
                self.plugin,
                report,
            ],
            cwd=self.source,
            env=self.environment,
            check=True,
        )
        output("path", report.as_posix())

    def test_editor(self):
        self.environment["_UMF_TEST_REPORT"] = str(self.work.parent / "umf-test-counts.json")
        subprocess.run(
            [sys.executable, self.suite / "RunEditorTest.py"], cwd=self.source, env=self.environment, check=True
        )

    def receipt(self):
        directory = self.suite / "Binaries" / self.ubt_platform
        identity = {
            "TargetName": self.target,
            "Platform": self.ubt_platform,
            "Architecture": self.architecture,
            "Configuration": self.configuration,
            "TargetType": self.target_type,
        }
        for path in directory.glob(f"{self.target}*.target"):
            document = json_object(path)
            if document.get("Architecture") in {"arm64-v8a", "aarch64", "ARM64"}:
                document["Architecture"] = "arm64"
            if all(document.get(key) == value for key, value in identity.items()):
                require(
                    (path.parent / document["Project"]).resolve() == self.project,
                    "UBT target receipt belongs to a different project",
                )
                for name in PLUGINS:
                    require(name in document["BuildPlugins"], f"UBT receipt is missing the {name} plugin")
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
            Path(entry).resolve() for entry in manifest["UhtPlugins"] if Path(entry).name == "ModFramework.Uht.dll"
        ]
        require(
            len(exporters) == 1 and exporters[0].is_relative_to(self.plugin) and exporters[0].is_file(),
            "UHT did not register the exporter from the expected ModFramework plugin",
        )

    def inspect_binary(self, path, kind):
        subprocess.run(
            self.modtool_build(
                "inspect-binary",
                "--file",
                path,
                "--platform",
                self.ubt_platform,
                "--architecture",
                self.architecture,
                "--kind",
                kind,
            ),
            cwd=self.source,
            env=self.environment,
            check=True,
        )

    def verify_game(self, receipt_path, receipt):
        if self.ubt_platform == "Android":
            images = [
                row["Path"]
                for row in receipt["BuildProducts"]
                if row["Type"] in {"Executable", "DynamicLibrary"}
                and row["Path"].startswith("$(ProjectDir)/Binaries/Android/")
                and row["Path"].endswith(("-arm64.so", "-arm64-v8a.so", "/arm64-v8a/libUnreal.so"))
            ]
            require(len(images) == 1, "Expected one Android ARM64 game image")
            self.inspect_binary(self.product(images[0]), "dynamic-library")
        else:
            launch = receipt["Launch"]
            require(
                launch.startswith("$(ProjectDir)/")
                and not launch.endswith((".stub", ".ipa"))
                and any(item["Path"] == launch and item["Type"] == "Executable" for item in receipt["BuildProducts"]),
                "UBT did not record the native Game executable as a project build product",
            )
            if self.ubt_platform == "IOS":
                from ios_build import verify_device_executable

                verify_device_executable(self.product(launch))
            else:
                self.inspect_binary(self.product(launch), "executable")

        graph_path = self.work / "game-modules.json"
        self.run_ubt("-Mode=JsonExport", f"-OutputFile={graph_path}", f"-Log={self.work / 'game-target.log'}")
        modules = json_object(graph_path)["Modules"]
        descriptors = [json_object(self.plugin.parent / name / f"{name}.uplugin") for name in PLUGINS]
        editor_modules = {"UnrealEd"} | {
            module["Name"]
            for descriptor in descriptors
            for module in descriptor["Modules"]
            if module["Type"] in {"Editor", "EditorNoCommandlet", "UncookedOnly"}
        }
        required = {self.project.stem, "ModLoader", "ModDistribution", "ModManagement"}
        if self.ubt_platform == "IOS":
            required.update(
                module["Name"]
                for descriptor in descriptors
                for module in descriptor["Modules"]
                if module["Type"] == "Runtime"
            )
        else:
            required.update({"ModEnv", "ModWASM", "ModBP", "GameExport"})
        require(required <= modules.keys(), f"Missing Game modules: {sorted(required - modules.keys())}")
        unexpected = sorted(editor_modules.intersection(modules))
        require(not unexpected, f"Editor-only modules in Game: {', '.join(unexpected)}")

        variant = self.suite / "Intermediate/ModTools/ModHeaderTool/HostTargets"
        variant /= self.variant
        rules = json_object(variant / "Target.json")["target"]
        require(rules["linkType"] == "Monolithic", "Expected a monolithic Development Game target")
        watch = variant / "watch.json"
        if watch.is_file():
            subprocess.run(
                self.modtool_build("finalize-target", "--contexts", watch, "--target-receipt", receipt_path),
                cwd=self.source,
                env=self.environment,
                check=True,
            )
        else:
            raise ValueError("Game build did not create its host binding watch context")

    def verify(self):
        receipt_path, receipt = self.receipt()
        self.verify_exporter()
        if self.target_type == "Game":
            self.verify_game(receipt_path, receipt)
        else:
            self.product(receipt["Launch"])
            module = "Infrastructure" if self.project.stem == "TestSuite" else self.project.stem
            modules = [
                item["Path"]
                for item in receipt["BuildProducts"]
                if item["Type"] == "DynamicLibrary"
                and item["Path"].startswith("$(ProjectDir)/")
                and Path(item["Path"]).stem.endswith("-" + module)
            ]
            require(len(modules) == 1, "UBT did not record the project Editor module binary")
            self.inspect_binary(self.product(modules[0]), "dynamic-library")
        print(f"Verified {self.target} {self.ubt_platform} {self.architecture} {self.configuration}.")


class Target:
    def __init__(self):
        require(engine_run(), "Engine SDK operations require an authorized Check run")
        self.candidate = json.loads(os.environ["CI_IDENTITY"])
        require(
            self.candidate == candidate_from_event(),
            "Candidate does not match the engine build source",
        )
        self.slug = os.environ["CI_TARGET"]
        self.key, phase = self.slug.rsplit("-", 1)
        require(phase in {"editor", "game"} and self.key in GAMES, f"Unsupported target: {self.slug}")
        require(phase == "game" or self.key in EDITORS, "Mobile targets cannot host an Editor")
        self.game = GAMES[self.key] if phase == "game" else None
        self.host = GAMES[self.key].host
        self.source = Path("source").resolve()
        self.installer = Path("umfci").resolve()
        self.work = Path(os.environ["RUNNER_TEMP"]).resolve() / "umf-development"
        self.sdk = self.work / "sdk"

    def configure(self):
        require(os.environ["CI_PHASE"] == ("game" if self.game else "editor"), "Inconsistent build phase")
        verify_checkout(self.source, self.candidate)
        native = {"amd64": "x64", "x86_64": "x64", "aarch64": "arm64", "arm64": "arm64"}
        require(
            self.host.runner == os.environ["CI_RUNNER"]
            and self.host.system == platform.system()
            and self.host.arch == native.get(platform.machine().lower())
            and self.host.arch == os.environ["RUNNER_ARCH"].lower(),
            "Runner OS, label or process architecture differs from the selected engine host",
        )
        output("verified", "true")
        output("host", self.host.key)
        (self.work / "logs").mkdir(parents=True, exist_ok=True)

    def verify_sdk(self):
        sdk = self.sdk
        version = json_object(sdk / "Engine/Build/Build.version")
        actual = ".".join(str(version[field]) for field in ("MajorVersion", "MinorVersion", "PatchVersion"))
        require(actual == ENGINE_VERSION, "Installed SDK reports a different Unreal version")
        require(self.editor_executable.is_file(), f"Cook engine is missing {self.editor_executable}")
        if self.game and self.game.platform in {"Android", "IOS"}:
            platform = self.game.platform
            binaries = sdk / "Engine/Binaries"
            receipt = binaries / platform / "UnrealGame.target"
            require(receipt.is_file(), f"Missing {platform} Development Game support")
            target = json_object(receipt)
            require(
                target.get("Platform") == platform and target.get("Configuration") == ENGINE_CONFIGURATION,
                f"Expected a {platform} Development engine receipt",
            )
            modules = binaries / self.host.platform / platform / "UnrealEditor.modules"
            require(modules.is_file(), f"Missing {platform} Cook modules")
            if platform == "Android":
                require(
                    target.get("Architecture") == self.game.arch
                    and (receipt.parent / "UnrealGame-arm64.so").is_file()
                    and (modules.parent / "libUnrealEditor-AndroidTargetPlatform.so").is_file(),
                    "Expected an Android ARM64 Game and Linux Android target platform",
                )
        if self.game:
            require(self.uat.is_file(), f"Cook engine is missing {self.uat}")
            pak = sdk / "Engine/Binaries" / self.host.platform / ("UnrealPak" + EXE)
            require(pak.is_file(), f"Cook engine is missing {pak}")

    @property
    def editor_executable(self):
        editor = {
            "Win64": "UnrealEditor-Cmd.exe",
            "Mac": "UnrealEditor.app/Contents/MacOS/UnrealEditor",
            "Linux": "UnrealEditor",
        }[self.host.platform]
        return self.sdk / "Engine/Binaries" / self.host.platform / editor

    @property
    def uat(self):
        script = "RunUAT.bat" if os.name == "nt" else "RunUAT.sh"
        return self.sdk / "Engine/Build/BatchFiles" / script

    def toolchain(self):
        sys.path.insert(0, str(self.installer / "Scripts"))
        from platforms import configure
        from resolve_dependencies import POLICY
        from targets import DOTNET_SDK, VERSION, select

        target = select(self.host.key + "-editor")
        target.require_native_host()
        require(target.runner == self.host.runner and VERSION == ENGINE_VERSION, "Unexpected UMFCI host toolchain")
        if self.host.system == "Linux":
            # UBT injects the in-tree Clang 18 builtin headers into the compilation database.
            # Keep the same compiler and sysroot external so libclang 21 uses its own intrinsics.
            version = POLICY["linux"]["sdk"]
            bundled = self.sdk / "Engine/Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64" / version
            external = self.work / "linux-toolchain" / version
            if (bundled / "ToolchainVersion.txt").is_file():
                external.parent.mkdir(exist_ok=True)
                bundled.rename(external)
            if (external / "ToolchainVersion.txt").is_file():
                os.environ["LINUX_MULTIARCH_ROOT"] = str(external)
        toolchain, _ = configure(target, self.work)
        dotnet_bin = shutil.which("dotnet")
        require(dotnet_bin, "The UMFCI .NET SDK is not installed")
        dotnet = Path(dotnet_bin).resolve()
        require(
            subprocess.check_output([dotnet, "--version"], cwd=self.installer, text=True).strip() == DOTNET_SDK,
            "Active .NET SDK differs from the UMFCI toolchain",
        )
        names = ("LINUX_MULTIARCH_ROOT", "DEVELOPER_DIR")
        environment = {key: os.environ[key] for key in names if key in os.environ}
        if self.host.system == "Windows":
            environment.update(UMF_MSVC_VERSION=toolchain["compiler"], UMF_WINDOWS_SDK_VERSION=toolchain["sdk"])
        environment.update(DOTNET_ROOT=str(dotnet.parent), UE_USE_SYSTEM_DOTNET="1")
        write_json(self.work / "toolchain-env.json", environment)
        # The executable embeds plugin resources and public headers outside Tools.
        # Never cache the installed SDK, the patched UBT or their download credentials.
        paths = ("UnrealPlugins/ModFramework", "LICENSE", "NOTICE.md", "Scripts/CI/build_target.py")
        inputs = subprocess.check_output(["git", "ls-tree", "HEAD", "--", *paths], cwd=self.source)
        key = hashlib.sha256(inputs)
        key.update(json.dumps(environment, sort_keys=True).encode())
        key.update(os.environ.get("ImageVersion", "").encode())
        output("tools-key", f"modtool-{self.host.key}-{engine_release_tag()}-{key.hexdigest()}")

    def environment(self, for_tests=False):
        path = self.work / "toolchain-env.json"
        toolchain = (
            {} if for_tests and os.environ.get("UMF_TEST_TOOLCHAIN", "success") != "success" else json_object(path)
        )
        environment = {**os.environ, **toolchain, "UMF_WITH_WASMTIME": "1"}
        for token in ("GH_TOKEN", "GITHUB_TOKEN", "PUBLIC_READ_TOKEN", "SDK_TOKEN", "ACTIONS_READ_TOKEN"):
            environment.pop(token, None)
        # Staged plugins are writable outside Git. Without this setting UBT treats
        # every copied file as edited and breaks up the metadata build's unity units.
        environment["UnrealBuildTool_BuildConfiguration__bUseAdaptiveUnityBuild"] = "false"
        if self.host.platform == "Mac":
            environment["UnrealBuildTool_BuildConfiguration__MinGameModuleSourceFilesForUnityBuild"] = "2"
            environment["UnrealBuildTool_BuildConfiguration__DebugInfo"] = "None"
        return environment

    def setup(self):
        tools = self.source / "UnrealPlugins/ModFramework/Tools"
        binary = tools / "build" / "ModTool" / f"ModTool{EXE}"
        if os.environ.get("CI_TOOLS_HIT") == "true" and binary.is_file() and os.access(binary, os.X_OK):
            print(f"Reusing ModTool for {self.host.key}")
            return
        arguments = [tools / ("Build.bat" if os.name == "nt" else "Build.sh"), "--jobs", "4"]
        if os.name != "nt":
            arguments.insert(0, "sh")
        environment = self.environment()
        if self.host.platform == "Mac":
            # Xcode 16.4 gates the header-only std::stop_token used by ModTool.
            # Do not pass this definition to Unreal or to any packaged game.
            environment["CXXFLAGS"] = (environment.get("CXXFLAGS", "") + " -D_LIBCPP_ENABLE_EXPERIMENTAL").strip()
        subprocess.run(arguments, cwd=self.source, env=environment, check=True)

    def prepare_ubt(self):
        environment = self.environment()
        dotnet = Path(environment["DOTNET_ROOT"]) / f"dotnet{EXE}"
        build_ubt(self.source, self.sdk, self.installer, dotnet, environment)

    def prepare_project(self):
        if self.game:
            from packaged_game import stage_game_project

            stage_game_project(self)
            return
        project = self.source / "TestSuite/TestSuite.uproject"
        plugins = self.source / "UnrealPlugins"
        roots = [(project.parent / root).resolve() for root in json_object(project)["AdditionalPluginDirectories"]]
        require(roots == [plugins], "TestSuite must discover the repository plugins via UnrealPlugins")
        for name in PLUGINS:
            require((plugins / name / f"{name}.uplugin").is_file(), f"Missing repository plugin {name}")
            require(not (project.parent / "Plugins" / name).exists(), f"Detected a stale TestSuite copy of {name}")

    def step(self, name):
        steps = {
            "configure": self.configure,
            "verify-sdk": self.verify_sdk,
            "toolchain": self.toolchain,
            "prepare-ubt": self.prepare_ubt,
            "setup": self.setup,
            "prepare-project": self.prepare_project,
        }
        if name in steps:
            steps[name]()
            return
        if self.game:
            from packaged_game import GamePipeline

            pipeline = GamePipeline(self, UnrealBuild)
            actions = {
                "build-editor": pipeline.build_editor,
                "build-game": pipeline.build_game,
            }
            if self.game.platform == "IOS":
                actions.update({"cook-ios": pipeline.cook_ios, "verify-ios": pipeline.verify_ios})
            else:
                actions.update(
                    {
                        "package-mods": pipeline.package_mods,
                        "package-game": pipeline.package_game,
                        "launch-game": pipeline.launch_game,
                    }
                )
            actions[name]()
            return

        project = self.source / "TestSuite/TestSuite.uproject"
        editor = UnrealBuild(
            self, project, self.host.platform, self.host.arch, "Editor", for_tests=name == "test-editor"
        )
        {
            "build-editor": editor.build,
            "verify-editor": editor.verify,
            "header-doc-report": editor.header_doc_report,
            "test-editor": editor.test_editor,
        }[name]()


if __name__ == "__main__":
    try:
        Target().step(sys.argv[1])
    except (BadZipFile, KeyError, OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
