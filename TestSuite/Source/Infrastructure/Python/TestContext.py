# Copyright (c) 2026 Nelaric Contributors
"""Resolve TestSuite inputs and run the real tools for the selected target."""

import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
from contextlib import suppress
from pathlib import Path


def not_run(reason):
    print(reason, file=sys.stderr)
    # The runner requires exit 77 and a nonempty reason to count not_run.
    Path(".umf-not-run").write_text(reason, encoding="utf-8")
    raise SystemExit(77)


def cancel_test(reason):
    # Preserve the cancellation reason for the runner's exit-78 handshake.
    Path(".umf-cancelled").write_text(reason, encoding="utf-8")
    raise SystemExit(78)


def expect_equal(actual, expected, subject):
    if actual != expected:
        raise AssertionError(f"{subject}\nExpected: {expected!r}\nActual: {actual!r}")


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def read_json(path):
    require(path.is_file(), f"Missing actual build output: {path}")
    return json.loads(path.read_text(encoding="utf-8-sig"))


def run(command, cwd=None, *, env=None):
    return subprocess.run(
        command,
        cwd=cwd,
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )


def output_of(process, subject):
    require(process.returncode == 0, f"{subject} exited with {process.returncode}\n{process.stdout[-6000:]}")
    return process.stdout


class TestContext:
    def __init__(self):
        self.root = Path(os.environ["UMF_TESTSUITE_ROOT"]).resolve(strict=True)
        self.run_dir = Path(os.environ["_UMF_TEST_RUN"]).resolve(strict=True)
        self.target_type = os.environ["UMF_TEST_TARGET"]
        self.target = {"Game": "TestSuite", "Editor": "TestSuiteEditor"}[self.target_type]
        self.project = self.root / "TestSuite.uproject"
        native = {"Windows": "Win64", "Linux": "Linux", "Darwin": "Mac"}[platform.system()]
        architecture = "arm64" if platform.machine().lower() in {"arm64", "aarch64"} else "x64"
        if native == "Linux" and architecture == "arm64":
            native = "LinuxArm64"
        self.platform = os.environ.get("UMF_UBT_PLATFORM", native)
        self.architecture = os.environ.get("UMF_UBT_ARCHITECTURE", architecture)
        self.configuration = os.environ.get("UMF_CONFIGURATION", "Development")
        self.variant = Path(self.target, self.platform, self.configuration, self.architecture)

    @property
    def plugin(self):
        if os.environ.get("UMF_TEST_PLUGIN", "success") != "success":
            not_run("The TestSuite project setup did not complete.")
        return self.root.parent / "UnrealPlugins/ModFramework"

    def modtool(self):
        filename = "ModTool.exe" if os.name == "nt" else "ModTool"
        path = self.plugin / "Tools/build/ModTool" / filename
        if path.is_file():
            return path
        if os.environ.get("UMF_TEST_TOOLS", "success") != "success":
            not_run("The native tools build did not provide ModTool.")
        raise FileNotFoundError(f"Missing {path}. Build ModTool in UnrealPlugins/ModFramework/Tools first.")

    def tool_command(self, group, command, *options):
        return [self.modtool(), group, command, *options]

    def engine(self):
        if os.environ.get("UMF_TEST_ENGINE", "success") != "success":
            not_run("The Unreal Engine SDK installation did not complete.")
        if sdk := os.environ.get("UMF_SDK"):
            return (Path(sdk) / "Engine").resolve(strict=True)
        if os.name == "nt":
            import winreg

            association = read_json(self.project)["EngineAssociation"]
            with suppress(OSError):
                with winreg.OpenKey(
                    winreg.HKEY_LOCAL_MACHINE, f"SOFTWARE\\EpicGames\\Unreal Engine\\{association}"
                ) as key:
                    install, _ = winreg.QueryValueEx(key, "InstalledDirectory")
                return (Path(install) / "Engine").resolve(strict=True)
        raise FileNotFoundError("UMF_SDK does not identify an installed Unreal Engine SDK.")

    def stage_host(self, destination, exports=True, *, plugin_root=None):
        destination.mkdir(parents=True, exist_ok=False)
        descriptor = read_json(self.project)
        search = self.plugin.parent if plugin_root is None else plugin_root
        if plugin_root is not None:
            # The isolated Blueprint authoring fixture installs the core plugin alone.
            descriptor["Plugins"] = [
                item
                for item in descriptor["Plugins"]
                if item["Name"] not in {"ModExtensions_Distribution", "ModExtensions_Convenience"}
            ]
        descriptor["AdditionalPluginDirectories"] = [search.resolve(strict=True).as_posix()]
        (destination / self.project.name).write_text(json.dumps(descriptor), encoding="utf-8")
        # Only stage the build registration. All hosts use the repository exporter sources.
        registration = Path("Plugins/TestSuiteUHT")
        (destination / registration).mkdir(parents=True)
        for file in ("TestSuiteUHT.uplugin", "TestSuiteUHT.ubtplugin.csproj"):
            shutil.copy2(self.root / registration / file, destination / registration / file)
        shutil.copytree(self.root / "Config", destination / "Config")
        shutil.copytree(
            self.root / "Source",
            destination / "Source",
            ignore=shutil.ignore_patterns("TestScripts", "__pycache__", "Exports"),
        )
        if exports:
            self.stage_exports(destination)
        return destination / self.project.name

    def ubt_command(self, project, *options):
        if os.environ.get("UMF_TEST_TOOLCHAIN", "success") != "success":
            not_run("The native UnrealBuildTool toolchain did not complete.")
        engine = self.engine()
        executable = "dotnet.exe" if os.name == "nt" else "dotnet"
        if root := os.environ.get("DOTNET_ROOT"):
            dotnet = Path(root) / executable
        else:
            tools = engine / "Binaries/ThirdParty/DotNet"
            prefix = {"Windows": "win", "Linux": "linux", "Darwin": "mac"}[platform.system()]
            dotnet = next(iter(sorted(tools.glob(f"*/{prefix}-{self.architecture}/{executable}"))), None)
        require(dotnet is not None and dotnet.is_file(), "Missing .NET runtime for the actual UnrealBuildTool")
        ubt = engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll"
        require(ubt.is_file(), f"Missing UnrealBuildTool: {ubt}")
        arguments = [
            self.target,
            self.platform,
            self.configuration,
            f"-Project={project}",
            f"-Architecture={self.architecture}",
            "-NoEngineChanges",
            "-WaitMutex",
            "-NoHotReloadFromIDE",
            "-NoUBA",
            "-NoUBALocal",
            "-MaxParallelActions=4",
        ]
        if self.platform in {"Linux", "LinuxArm64"}:
            arguments.append("-NoDumpSyms")
        if self.platform == "Win64":
            for name, flag in (
                ("UMF_MSVC_VERSION", "CompilerVersion"),
                ("UMF_WINDOWS_SDK_VERSION", "WindowsSDKVersion"),
            ):
                if value := os.environ.get(name):
                    arguments.append(f"-{flag}={value}")
        return [dotnet, ubt, *arguments, *options]

    def ubt(self, project, *options, metadata=None):
        env = None if metadata is None else {**os.environ, "UMF_METADATA_INPUTS": str(metadata)}
        return run(self.ubt_command(project, *options), cwd=self.engine() / "Source", env=env)

    def import_game_metadata(self, project):
        workspace = os.environ.get("UMF_TEST_GAME_WORKSPACE")
        if self.target_type != "Game" or not workspace:
            return None
        workspace = Path(workspace).resolve(strict=True)
        handoff = read_json(workspace.parent / "game-host.json")
        require(
            Path(handoff["workspace"]).resolve(strict=True) == workspace == self.run_dir,
            "The Editor metadata handoff belongs to a different Game workspace.",
        )
        output_of(
            run(
                self.tool_command(
                    "build",
                    "import-metadata",
                    "--project",
                    project,
                    "--engine",
                    self.engine(),
                    "--target",
                    self.target,
                    "--platform",
                    self.platform,
                    "--configuration",
                    self.configuration,
                    "--architecture",
                    self.architecture,
                    "--metadata-bundle",
                    handoff["metadata"],
                    "--source-commit",
                    handoff["commit"],
                    "--engine-commit",
                    handoff["engineCommit"],
                ),
                cwd=project.parent,
            ),
            "Import verified Editor metadata into the incremental Game fixture",
        )
        return project.parent / "Intermediate/ModTools/ModHeaderTool/HostTargets" / self.variant / "Metadata"

    def stage_exports(self, destination):
        source = self.root / "Source/Common"
        common = destination / "Source/Common"
        common.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source / "Common.Build.cs", common)
        for template in sorted((source / "Exports").glob("*.in")):
            # Stage the exports only for the host build, keeping the base target independent of the fixtures.
            visibility = "Public" if template.stem.endswith(".h") else "Private"
            directory = common / visibility
            directory.mkdir(exist_ok=True)
            shutil.copy2(template, directory / template.stem)

    def build_host(self):
        if os.environ.get("UMF_TEST_TOOLCHAIN", "success") != "success":
            not_run("The native toolchain required for the generated host did not complete.")
        if self.target_type == "Editor" and os.environ.get("CI_SHARED_EDITOR") == "true":
            self.require_base_build(self.root)
            self.target_receipt(self.run_dir / "Host")
            return
        if self.target_type == "Game" and os.environ.get("UMF_TEST_GAME_HANDOFF", "success") != "success":
            not_run("The CI Game host did not complete its Editor metadata handoff and link.")
        if self.target_type == "Game" and (workspace := os.environ.get("UMF_TEST_GAME_WORKSPACE")):
            require(
                self.run_dir == Path(workspace).resolve(strict=True),
                "The prepared Game workspace differs from the test workspace.",
            )
            project = self.run_dir / "Host"
            _, receipt = self.target_receipt(project)
            self.product(project, receipt["Launch"])
            return
        project = self.run_dir / "Host" / self.project.name
        log = self.run_dir / "host-build.log"
        self.stage_host(project.parent)
        steps = []
        if self.target_type == "Game":
            plan = self.run_dir / "host-actions.json"
            steps.append((f"-WriteOutdatedActions={plan}", f"-Log={self.run_dir / 'host-actions.ubt.log'}"))
        steps.append((f"-Log={self.run_dir / 'host-build.ubt.log'}",))
        with log.open("wb") as stream:
            for step in steps:
                result = subprocess.run(
                    self.ubt_command(project, *step),
                    cwd=self.engine() / "Source",
                    stdout=stream,
                    stderr=subprocess.STDOUT,
                    check=False,
                )
                if result.returncode:
                    stream.flush()
                    raise RuntimeError(f"UBT exited with {result.returncode}. {self.host_failure()}")
        if self.target_type == "Game":
            self.record_hook_objects(plan, project.parent)

    def record_hook_objects(self, plan, project_root):
        objects = []
        for action in read_json(plan)["Actions"]:
            _, marker, source_hash = action["CommandVersion"].rpartition(" HookSource=")
            if marker:
                outputs = [
                    Path(item) for item in action["ProducedItems"] if Path(item).suffix.lower() in {".o", ".obj"}
                ]
                require(len(outputs) == 1, f"Expected one UBT Hook object for {action['StatusDescription']}")
                obj = outputs[0].resolve(strict=True)
                require(obj.is_relative_to(project_root), f"Hook object is outside the built host: {obj}")
                with obj.open("rb") as stream:
                    object_hash = hashlib.file_digest(stream, "sha256").hexdigest()
                objects.append({"generatedHash": source_hash, "object": str(obj), "objectHash": object_hash})
        require(objects, "UBT did not compile the generated Hook source.")
        (self.run_dir / "HookObjects.json").write_text(json.dumps({"objects": objects}), encoding="utf-8")

    def host_failure(self):
        log = self.run_dir / "host-build.log"
        transcript = log.read_text(encoding="utf-8", errors="replace") if log.exists() else str(log)
        # Parallel compile actions can push the first compiler or linker error far above the log tail.
        failures = [
            line for line in transcript.splitlines() if ": error" in line.lower() or "fatal error" in line.lower()
        ]
        first = "\n".join(failures[:6])[:2500]
        return f"UBT did not build {self.target} with the real Common exports.\n{first}\n{transcript[-5000:]}"

    def built_host(self):
        self.require_stage("HostBuild")
        return self.run_dir / "Host"

    def base_project_root(self) -> Path:
        """Use the verified host's real build products when it also supplies the Editor tests."""
        if self.target_type == "Editor" and os.environ.get("CI_SHARED_EDITOR") == "true":
            return self.built_host()
        self.require_base_build(self.root)
        return self.root

    def require_stage(self, stage):
        if (self.run_dir / f"{stage}.ready").is_file():
            return
        cancelled = self.run_dir / f"{stage}.cancelled"
        if cancelled.is_file():
            cancel_test(cancelled.read_text(encoding="utf-8"))
        failure = self.run_dir / f"{stage}.failed"
        if failure.is_file():
            not_run(f"{stage} did not complete: {failure.read_text(encoding='utf-8')}")
        Path(".umf-prepare").write_text(stage, encoding="utf-8")
        raise SystemExit(76)

    def require_base_build(self, project_root):
        if project_root == self.root and os.environ.get("UMF_TEST_BASE_BUILD", "success") != "success":
            not_run(f"The base {self.target} build did not complete.")

    def target_receipt(self, project_root):
        self.require_base_build(project_root)
        identity = (self.target, self.platform, self.configuration, self.architecture, self.target_type)
        fields = ("TargetName", "Platform", "Configuration", "Architecture", "TargetType")
        for path in sorted((project_root / "Binaries" / self.platform).glob(f"{self.target}*.target")):
            receipt = read_json(path)
            if tuple(receipt.get(key) for key in fields) == identity:
                expect_equal(
                    (path.parent / receipt["Project"]).resolve(),
                    project_root / self.project.name,
                    "UBT receipt project",
                )
                return path, receipt
        raise FileNotFoundError(f"No matching UBT target receipt under {project_root}: {identity}")

    def product(self, project_root, value):
        for prefix in ("$(ProjectDir)/", "$(EngineDir)/"):
            if value.startswith(prefix):
                root = project_root if prefix == "$(ProjectDir)/" else self.engine()
                path = (root / value.removeprefix(prefix)).resolve(strict=True)
                require(
                    path.is_relative_to(root) and path.is_file() and path.stat().st_size > 0,
                    f"Invalid UBT build product: {path}",
                )
                return path
        raise ValueError(f"Unrecognized UBT build product: {value}")
