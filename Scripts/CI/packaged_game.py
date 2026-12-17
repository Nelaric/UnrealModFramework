# Copyright (c) 2026 Nelaric Contributors
"""Build a Game and cook device content or exercise freshly packaged Mods."""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
import uuid
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from build_matrix import GAME_PROBES
from common import json_object, output, require, sha256, write_json

TEMPLATES = Path(__file__).with_name("Game")
PROJECT = "ModProbe"
HEADLESS_ARGS = ("-NullRHI", "-NoShaderCompile")
MAC_HEADLESS_ARGS = ("-skipminspeccheck", "-buildmachine", "-notracethreading")
WINDOWS_DDC = "-ddc=InstalledNoZenLocalFallback"
MODS = {
    "portable": ("PortableProbe", "c1f82a7642fe4255bf73634957678dd8"),
    "mixed": ("MixedProbe", "972f49ea83d541c0a184e3f6f4b288ac"),
}


def materialize(source, target, **tokens):
    text = (TEMPLATES / source).read_text(encoding="utf-8")
    for key, value in tokens.items():
        text = text.replace(f"@{key}@", value)
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text, encoding="utf-8")


def stage_game_project(job):
    """Create a normal game with no TestSuite modules or automation entry points."""
    root = job.work / PROJECT
    root.mkdir()
    materialize("ModProbe.uproject.in", root / "ModProbe.uproject")
    materialize("DefaultEngine.ini.in", root / "Config/DefaultEngine.ini")
    if job.game.platform == "Android":
        # UE 5.6 discovers project platform extensions by walking the platform folders under Config.
        materialize("DefaultDeviceProfiles.ini.in", root / "Config/Android/AndroidDeviceProfiles.ini")
        materialize("AndroidNullRHI.ini.in", root / "Platforms/Android/Config/DataDrivenPlatformInfo.ini")
    materialize("DefaultGame.ini.in", root / "Config/DefaultGame.ini")
    materialize("DefaultGameMod.ini.in", root / "Config/DefaultGameMod.ini")
    for kind, name in (("Game", PROJECT), ("Editor", PROJECT + "Editor")):
        materialize("Probe.Target.cs.in", root / f"Source/{name}.Target.cs", NAME=name, KIND=kind)
    for template in (TEMPLATES / "Source").rglob("*.in"):
        relative = template.relative_to(TEMPLATES)
        materialize(relative, root / relative.with_suffix(""))

    script = job.source / "Scripts" / ("GetDevelopmentPlugin.bat" if os.name == "nt" else "GetDevelopmentPlugin.sh")
    command = [script] if os.name == "nt" else ["sh", script]
    subprocess.run(command, cwd=job.source, env=job.environment(), check=True)
    distribution = job.source / "UnrealPlugins/ModFramework/Intermediate/Dist"
    for name in ("ModFramework", "ModExtensions_Distribution"):
        shutil.copytree(distribution / name, root / "Plugins" / name, symlinks=True)


def execute(command, work, environment, log, timeout=1800):
    """Keep command logs in the job artifact and surface concise diagnostics on failure."""
    print(f"Running {log.stem}", flush=True)
    try:
        with log.open("wb") as stream:
            subprocess.run(
                command,
                cwd=work,
                env=environment,
                stdout=stream,
                stderr=subprocess.STDOUT,
                check=True,
                timeout=timeout,
            )
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
        with log.open("rb") as stream:
            stream.seek(max(0, log.stat().st_size - 8192))
            print(stream.read().decode("utf-8", "replace"), file=sys.stderr)
        raise


class GamePipeline:
    """Build the Editor and Game with the same installed engine in a private project."""

    def __init__(self, job, build):
        self.job = job
        self.target = job.game
        self.root = job.work / PROJECT
        self.project = self.root / "ModProbe.uproject"
        self.logs = job.work / "logs"
        self.archive = job.work / "archive"
        self.inputs = self.root / "Content/cimods"
        self.editor = build(job, self.project, job.host.platform, job.host.arch, "Editor")
        self.game = build(job, self.project, self.target.platform, self.target.arch, "Game")
        if self.target.platform == "Win64":
            # The SDK builds child targets outside ModProbe.Target.cs. These
            # probes consume the PE images, never the separate debug files.
            for target in (self.editor, self.game):
                target.environment["UnrealBuildTool_BuildConfiguration__DebugInfo"] = "None"
                target.environment["UnrealBuildTool_BuildConfiguration__MinGameModuleSourceFilesForUnityBuild"] = "2"

    def build_editor(self):
        if self.target.platform == "IOS":
            # iOS needs the native reflection producer and Cook commandlet only.
            # The actual iPhoneOS Game still builds all linked bindings.
            self.editor.run_ubt("-MHTBootstrap", f"-Log={self.logs / 'ModProbeEditor.log'}")
        elif self.target.platform == "Android":
            import android_device

            # The Linux Editor uses its host toolchain. Android SDK variables
            # written to GITHUB_ENV are needed only in the next Game step.
            with ThreadPoolExecutor(max_workers=1) as pool:
                setup = pool.submit(android_device.prepare)
                self.editor.build()
                setup.result()
        else:
            self.editor.build()
        self.editor.verify()

    def build_game(self):
        if self.target.platform != "IOS":
            self.build_author_plugin()
            self.install_host_plugin(self.author_plugin())
        if self.target.platform == "Win64":
            # The author step already exported this precise Game variant. The
            # newly installed Game-only plugin cannot change the Editor catalog.
            # Keep the Game UHT, native link and final binding verification.
            inputs = self.root / "Intermediate/ModTools/SDKContracts/HostTargets" / self.game.variant / "Metadata"
            options = json_object(inputs / "MetadataOptions.json")
            require(Path(options["Project"]).resolve(strict=True) == self.project, "Wrong Game metadata producer")
            self.game.environment["UMF_METADATA_INPUTS"] = str(inputs)
        self.game.build()
        self.game.verify()

    def commandlet(self, project, task, *arguments, label, timeout=1800):
        command = [
            self.job.editor_executable,
            project,
            f"-run={task}",
            *arguments,
            "-unattended",
            *HEADLESS_ARGS,
            "-NoSound",
            "-NoSplash",
            "-NoP4",
            "-stdout",
            "-FullStdOutLogOutput",
        ]
        if self.job.host.platform == "Mac":
            command.extend(MAC_HEADLESS_ARGS)
        elif self.job.host.platform == "Win64":
            command.append(WINDOWS_DDC)
        execute(command, project.parent, self.editor.environment, self.logs / f"{label}.log", timeout=timeout)

    def cook_ios(self):
        """Cook the entry map with the Mac Editor without packaging or deploying an IPA."""
        self.commandlet(
            self.project,
            "Cook",
            f"-TargetPlatform={self.target.cook}",
            "-Map=/Engine/Maps/Entry",
            "-CookSinglePackage",
            label="cook-ios",
            timeout=290 * 60,
        )

    def verify_ios(self):
        from ios_build import verify_products

        evidence = verify_products(self.game)
        evidence.update(
            commit=self.job.candidate["commit"],
            run=os.environ["GITHUB_RUN_ID"],
            target=self.target.cook_target,
            cook=self.target.cook,
        )
        write_json(self.job.work / "ios-build.json", evidence)
        output("ios-build", json.dumps(evidence))

    def build_author_plugin(self):
        execute(
            [
                self.editor.modtool,
                "sdk",
                "build-author-sdk",
                "--engine",
                self.editor.engine,
                "--project",
                self.project,
            ],
            self.root,
            self.editor.environment,
            self.logs / "author-sdk.log",
        )

    def author_plugin(self):
        result = json_object(self.root / "Intermediate/ModTools/DevelopmentSDK/AuthorResult.json")
        sdk = Path(result["authorPlugin"]).resolve(strict=True)
        require(
            result["status"] == "Built"
            and sdk.is_relative_to(self.root / "Saved/ModTools/DevelopmentSDK")
            and (sdk / f"{sdk.name}.uplugin").is_file(),
            "Missing author plugin from the current Game project",
        )
        return sdk

    def install_host_plugin(self, author):
        # Only the game-side GameExport module registers the generated parent catalog with ModBP.
        log = self.logs / "host-sdk.log"
        with log.open("wb") as stream:
            result = subprocess.run(
                [self.editor.modtool, "sdk", "build-bundle", "--project", self.project],
                cwd=self.root,
                env=self.editor.environment,
                stdout=subprocess.PIPE,
                stderr=stream,
                timeout=1800,
                check=False,
            )
        require(result.returncode == 0, log.read_text(encoding="utf-8", errors="replace")[-6000:])
        receipt = json.loads(result.stdout)
        bundle = Path(receipt["bundle"]).resolve(strict=True)
        require(
            receipt["status"] == "Built" and bundle.is_relative_to(self.root / "Saved/ModTools/DevelopmentSDK"),
            "Missing versioned SDK for the current Game project",
        )
        manifest = json_object(bundle / "Manifest.json")
        require(
            manifest["pluginName"] == author.name
            and manifest["contractHash"] == json_object(author / "Manifest.json")["contractHash"],
            "The author and host SDKs must describe the same export contract",
        )
        host = bundle / "Host/Plugins" / author.name
        descriptor = json_object(host / f"{author.name}.uplugin")
        require(descriptor["UMFSharedRuntimeModule"] == "GameExport", "Missing generated GameExport host module")
        shutil.copytree(host, self.root / "Plugins" / author.name, symlinks=True)
        project = json_object(self.project)
        project["Plugins"].append({"Name": author.name, "Enabled": True, "TargetAllowList": ["Game"]})
        write_json(self.project, project)

    def package_mods(self):
        sdk = self.author_plugin()
        self.inputs.mkdir(parents=True)
        token = uuid.uuid4().hex
        hashes = [self.package_mod(key, sdk, token) for key in MODS]
        # Shipping these files as UFS data also works in mobile application sandboxes.
        group, _ = GAME_PROBES[self.target.platform]
        (self.inputs / "plan.txt").write_text("\n".join([token, *hashes, group]) + "\n", encoding="ascii")

    def package_mod(self, key, sdk, token):
        name, guid = MODS[key]
        root = self.job.work / name
        project = root / f"{name}.uproject"
        (root / "Content").mkdir(parents=True)
        (root / "Config").mkdir()
        (root / "Config/DefaultGame.ini").write_text(f"[Mod]\nGuid={guid}\n", encoding="ascii")
        write_json(
            project,
            {
                "FileVersion": 3,
                "EngineAssociation": "5.6",
                "DisableEnginePluginsByDefault": True,
                "Plugins": [{"Name": sdk.name, "Enabled": True}],
            },
        )
        shutil.copytree(sdk, root / "Plugins" / sdk.name, symlinks=True)
        materialize(
            "Instance.h.in",
            root / f"Source/{name}/Public/{name}.h",
            NAME=name,
            TOKEN=f"{key}-{token}",
        )
        if key == "mixed":
            asset = root / "Content/BP_Probe.uasset"
            self.commandlet(self.project, "MakeProbeAsset", f"-AssetOutput={asset}", label="create-blueprint")
            require(asset.is_file() and asset.stat().st_size, "Editor did not save the Blueprint")

        request = root / "Saved/ModPackaging/CI/Request.json"
        destination = self.inputs / f"{key}.mod"
        write_json(
            request,
            {
                "format": "UMF.ModPackageBuildRequest",
                "schemaVersion": 0,
                "packageProject": True,
                "pluginName": name,
                "modVersion": "1.0.0",
                "cookTarget": self.target.cook_target if key == "mixed" else "",
                "extensionsFile": "",
                "outputFile": str(destination),
                "timeoutMinutes": 25,
            },
        )
        self.commandlet(project, "ModPackage", f"-Request={request}", label=f"package-{key}")
        result = json_object(request.with_name("Result.json"))
        require(result["status"] == "Packaged", result.get("error", "Mod packaging failed"))
        require(Path(result["artifact"]).resolve(strict=True) == destination, "Unexpected packaged Mod path")
        digest = sha256(destination)
        require(result["sha256"] == digest and result["size"] == destination.stat().st_size, "Invalid Mod output")
        return digest

    def package_game(self):
        self.archive.mkdir()
        command = [
            self.job.uat,
            "BuildCookRun",
            f"-project={self.project}",
            "-noP4",
            "-unattended",
            "-utf8output",
            "-installed",
            "-nocompile",
            "-skipbuildeditor",
            "-nocompileeditor",
            f"-platform={self.target.platform}",
            f"-architecture={self.target.arch}",
            "-clientconfig=Development",
            "-map=/Engine/Maps/Entry",
            "-cook",
            "-pak",
            "-stage",
            "-package",
            "-archive",
            f"-archivedirectory={self.archive}",
        ]
        # Cook the explicit entry map and its hard references without generating a global shader map.
        cooker = [*HEADLESS_ARGS, "-CookSinglePackage", "-NoSound"]
        if self.job.host.platform == "Mac":
            # Use the app executable validated by the Mac Cook distribution.
            command.append(f"-unrealexe={self.job.editor_executable}")
            cooker.extend(["-NoSplash", *MAC_HEADLESS_ARGS])
        elif self.job.host.platform == "Win64":
            cooker.append(WINDOWS_DDC)
        command.append("-AdditionalCookerOptions=" + " ".join(cooker))
        if self.target.platform == "Android":
            # The emulator starts the packaged activity, so stage the headless flags inside the APK.
            runtime = [*HEADLESS_ARGS, "-AllowCPUDevices", "-Unattended", "-NoSound", "-NoSplash"]
            command.extend(["-cookflavor=ASTC", "-cmdline=" + " ".join(runtime)])
        if os.name != "nt":
            command.insert(0, "bash")
        cook_minutes = 290 if self.target.platform == "Mac" else 60
        execute(command, self.root, self.game.environment, self.logs / "cook-game.log", timeout=cook_minutes * 60)

    def launch_desktop(self, token, expected):
        relative = {
            "Win64": "ModProbe/Binaries/Win64/ModProbe.exe",
            "Linux": "ModProbe/Binaries/Linux/ModProbe",
            "Mac": "ModProbe.app/Contents/MacOS/ModProbe",
        }[self.target.platform]
        matches = [item for item in self.archive.glob("**/" + relative) if item.is_file()]
        require(len(matches) == 1, f"Expected one packaged {relative}, found {matches}")
        executable = matches[0]
        self.game.inspect_binary(executable, "executable")
        log = self.logs / "Game.log"
        command = [
            executable,
            "-Unattended",
            *HEADLESS_ARGS,
            "-NoSound",
            "-NoSplash",
            "-NoPause",
            "-stdout",
            "-FullStdOutLogOutput",
            "-SaveToUserDir",
            f"-UserDir={self.job.work / 'user'}",
            f"-abslog={log}",
        ]
        if self.target.platform == "Mac":
            command.extend(MAC_HEADLESS_ARGS)
        process_log = self.logs / "process.log"
        execute(command, executable.parent, self.game.environment, process_log, timeout=180)
        # Packaged Mac apps emit the probe result to stdout without creating the requested absolute log.
        report_path = process_log if self.target.platform == "Mac" else log
        report = report_path.read_text(encoding="utf-8-sig", errors="replace")
        require(f"UMF_LOAD_FAILED {token}" not in report, "The packaged game rejected a Mod")
        require(f"UMF_LOAD_OK {token} {expected}" in report, "Missing Mod loads or assigned Game cases")

    def launch_game(self):
        if self.target.platform == "Android":
            import android_device

            with android_device.emulator(self.logs) as process:
                self.package_mods()
                self.package_game()
                self.confirm_load(process)
        else:
            self.confirm_load(None)

    def confirm_load(self, emulator):
        token, portable, mixed, group = (self.inputs / "plan.txt").read_text(encoding="ascii").splitlines()
        require(re.fullmatch("[a-f0-9]{32}", token), "Expected a unique package run ID")
        suite, cases = GAME_PROBES[self.target.platform]
        require(group == suite, "Game test group differs from the target plan")
        expected = ",".join(cases)
        if self.target.platform == "Android":
            import android_device

            android_device.run_on_device(emulator, android_device.select_apk(self.archive), token, expected, self.logs)
        else:
            self.launch_desktop(token, expected)
        print(f"{group} passed: {expected}")
        evidence = {
            "commit": self.job.candidate["commit"],
            "run": os.environ["GITHUB_RUN_ID"],
            "target": self.target.cook_target,
            "runtime": self.target.runtime,
            "cook": self.target.cook,
            "wasm": portable,
            "mixed": mixed,
            "loaded": True,
            "cases": cases,
        }
        write_json(self.job.work / "mod-load.json", evidence)
        output("mod-load", json.dumps(evidence))
