# Copyright (c) 2026 Nelaric Contributors
"""Publish and restore the actual test inputs a Development CI Editor can supply."""

import shutil
import subprocess
import tempfile
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from development import PLATFORMS, json_object, require, sha256
from game_checkpoint import logical_path, write_json
from test_mod_release import TARGETS, install_release, unpack_fixture, verify_stage
from testsuite_handoff import metadata_producer

ARTIFACT_DIRECTORY = "editor-test-inputs"
TEST_INPUT_RECORD = "test-inputs.json"
STAGES = {"Pak": "PackagedGame", "IoStore": "IoStoreGame"}
PREREQUISITES = {*STAGES.values(), "Author-Pak", "Author-IoStore", "SDKEditor"}
GENERATED_INPUTS = Path("Intermediate/ModTools/ModHeaderTool")
AUTOMATION_TOOL = Path("Binaries/DotNET/AutomationTool/AutomationTool.dll")
EDITOR_IMAGES = {"Win64": "UnrealEditor-Cmd.exe", "Linux": "UnrealEditor",
                 "Mac": "UnrealEditor.app/Contents/MacOS/UnrealEditor"}


def sdk_inputs(platform):
    return AUTOMATION_TOOL, Path("Binaries") / platform / "UnrealEditor.modules"


def game_host(root, backend, target):
    _, _, _, architecture, platform = PLATFORMS[target]
    return root / backend / "Hosts" / platform / architecture


def author_ready(author):
    resources = author / "Plugins/ModDevelopmentSDKEditor/Resources"
    return (author / "TestSuite.uproject").is_file() and all(
        (resources / name).is_file() for name in ("BuildService.json", "SdkContract.json", "Submit.py"))


def copy_fixture(source, destination, ignore=None):
    root = source.resolve(strict=True)
    require(root == source and source.is_dir(), f"Invalid Editor fixture directory: {source}")
    for path in source.rglob("*"):
        require(not path.is_symlink() and path.resolve().is_relative_to(root) and (path.is_file() or path.is_dir()),
                f"Unsupported Editor fixture file: {path}")
    shutil.copytree(source, destination, ignore=ignore)


def archive_inputs(source, destination):
    with ZipFile(destination, "x", ZIP_DEFLATED, compresslevel=4) as archive:
        for path in sorted(source.rglob("*")):
            require(not path.is_symlink() and (path.is_file() or path.is_dir()), f"Unsupported Editor input file: {path}")
            if path.is_file():
                archive.write(path, path.relative_to(source).as_posix())


class EditorTestInputs:
    def __init__(self, handoff):
        self.handoff = handoff
        self.build = handoff.build
        self.producer = handoff.producer
        self.directory = self.build.work / ARTIFACT_DIRECTORY
        self.record = self.build.work / TEST_INPUT_RECORD
        self.targets = tuple(key for key in PLATFORMS if metadata_producer(key) == self.producer)

    def editor_generation(self, destination):
        build = self.build
        variant = Path(build.target, build.ubt_platform, build.configuration, build.architecture)
        source = self.handoff.host.parent / GENERATED_INPUTS
        target = destination / GENERATED_INPUTS
        generated = source / "Generated" / variant
        manifest = json_object(generated / f"{build.project.stem}.generated-artifacts.json")
        require((manifest["format"], manifest["status"], manifest["target"], manifest["platform"],
                 manifest["configuration"], manifest["architecture"])
                == ("UMF.GeneratedArtifacts", "Complete", *variant.parts),
                "Editor SDK generation does not match the native producer.")
        copy_fixture(generated, target / "Generated" / variant)
        records = target / "HostTargets" / variant
        records.mkdir(parents=True)
        for name in ("Target.json", "watch.json"):
            record = source / "HostTargets" / variant / name
            require(record.is_file() and record.resolve().is_relative_to(source), f"Invalid Editor target record: {record}")
            shutil.copy2(record, records)

    def stage_inputs(self, source, destination, target, pin):
        if target in TARGETS:
            install_release(pin, target, destination / "Pak")
        prerequisites = {}
        for backend, key in STAGES.items():
            current = game_host(destination, backend, target)
            published = game_host(source, backend, target)
            if not current.is_dir() and published.exists():
                verify_stage(published, target, backend)
                copy_fixture(published, current)
            prerequisites[key] = "" if current.is_dir() else f"Editor has no published {backend} Stage and Registry for {target}."
            for directory in ("Mods", "PrebuiltMods"):
                cached = source / backend / directory
                staged = destination / backend / directory
                if cached.exists() and not staged.exists():
                    copy_fixture(cached, staged)
        return prerequisites

    def author_input(self, source, destination, backend, target):
        author = source / backend / "Author"
        if not author.exists():
            return f"Editor has no published {backend} author project and SDK."
        require(author_ready(author), f"Incomplete published {backend} author project: {author}")
        if target != self.producer:
            return f"No native Editor author SDK for {target} in {self.producer}."
        copy_fixture(author, destination / backend / "Author",
                     ignore=shutil.ignore_patterns("Saved", "DerivedDataCache", ".git"))
        return ""

    def export(self, pin):
        build = self.build
        require(build.target_type == "Editor" and self.handoff.platform == self.producer,
                "Only the assigned Editor can publish test inputs.")
        source = Path(build.environment.get("UMF_TEST_PACKAGING_ROOT", build.suite / "TestMods/Packages"))
        source = (build.source / source).resolve()
        identity = self.handoff.identity(self.producer + "-editor")
        self.directory.mkdir()
        targets = {}
        producer_errors = []
        editor_workspace = None
        sdk_paths = sdk_inputs(build.ubt_platform)
        missing = [path.name for path in sdk_paths if not (build.engine / path).is_file()]
        sdk_reason = f"Installed Editor SDK is missing {', '.join(missing)} for ModSDKTool planning." if missing else ""
        for target in self.targets:
            with tempfile.TemporaryDirectory(prefix="test-inputs-", dir=build.work) as work:
                root = Path(work).resolve()
                packages = root / "Packages"
                prerequisites = self.stage_inputs(source, packages, target, pin)
                for backend in STAGES:
                    prerequisites[f"Author-{backend}"] = self.author_input(source, packages, backend, target)
                if target == self.producer:
                    if not sdk_reason:
                        try:
                            self.handoff.call("build-project-host")
                        except subprocess.CalledProcessError as error:
                            sdk_reason = f"Editor SDK generation failed with exit code {error.returncode}."
                            producer_errors.append(sdk_reason)
                        else:
                            self.editor_generation(root / "SDKEditor")
                            editor_workspace = self.handoff.workspace
                            (editor_workspace / "HostBuild.ready").touch()
                    prerequisites["SDKEditor"] = sdk_reason
                else:
                    prerequisites["SDKEditor"] = f"No native Editor SDK generation for {target} in {self.producer}."
                sdk_files = sdk_paths if not prerequisites["SDKEditor"] else ()
                if any(not prerequisites[f"Author-{backend}"] for backend in STAGES):
                    sdk_files += (Path("Binaries") / build.ubt_platform / EDITOR_IMAGES[build.ubt_platform],)
                archive = self.directory / f"{target}.zip"
                archive_inputs(root, archive)
                targets[target] = {"prerequisites": prerequisites, "archiveSha256": sha256(archive),
                                   "sdkFiles": {path.as_posix(): sha256(build.engine / path) for path in sdk_files}}
                for reason in filter(None, prerequisites.values()):
                    print(f"{target}: {reason}", flush=True)
        write_json(self.directory / "manifest.json", {"schemaVersion": 1, "identity": identity, "targets": targets})
        record = {"prerequisites": targets[self.producer]["prerequisites"], "producerErrors": producer_errors}
        if editor_workspace is not None:
            record["editorWorkspace"] = str(editor_workspace)
        write_json(self.record, record)

    def restore(self, install_sdk):
        build = self.build
        target = self.handoff.platform
        require(build.target_type == "Game", "Editor test inputs can only be restored into a Game target.")
        manifest = json_object(self.directory / "manifest.json")
        require(manifest["schemaVersion"] == 1 and manifest["identity"] == self.handoff.identity(self.producer + "-editor"),
                "Editor test inputs belong to a different CI candidate, SDK, or producer.")
        require(set(manifest["targets"]) == set(self.targets), "Editor did not describe every assigned Game target.")
        entry = manifest["targets"][target]
        prerequisites = entry["prerequisites"]
        require(isinstance(prerequisites, dict) and set(prerequisites) == PREREQUISITES
                and all(isinstance(reason, str) for reason in prerequisites.values()),
                "Invalid Editor test prerequisite decisions.")
        archive = self.directory / f"{target}.zip"
        require(archive.is_file() and not archive.is_symlink() and sha256(archive) == entry["archiveSha256"],
                f"Editor test input archive integrity check failed for {target}.")
        destination = build.work / "test-fixtures"
        destination.mkdir()
        unpack_fixture(archive, destination, {"Packages", "SDKEditor"}, "Editor test inputs")
        packages = destination / "Packages"
        packages.mkdir(exist_ok=True)
        for backend, key in STAGES.items():
            if not prerequisites[key]:
                verify_stage(game_host(packages, backend, target), target, backend)
            if not prerequisites[f"Author-{backend}"]:
                require(author_ready(packages / backend / "Author"), f"Missing the declared {backend} author SDK.")
        record = {"prerequisites": prerequisites, "packages": str(packages)}
        if not prerequisites["SDKEditor"]:
            generation = destination / "SDKEditor"
            require((generation / GENERATED_INPUTS).is_dir(), "Missing the declared native Editor SDK generation.")
            record["sdkEditor"] = str(generation)

        sdk_files = set(sdk_inputs(build.ubt_platform)) if "sdkEditor" in record else set()
        if any(not prerequisites[f"Author-{backend}"] for backend in STAGES):
            require(target == self.producer, "Author SDK inputs must match the native Game host.")
            sdk_files.add(Path("Binaries") / build.ubt_platform / EDITOR_IMAGES[build.ubt_platform])
        require(set(entry["sdkFiles"]) == {name.as_posix() for name in sdk_files},
                "Unexpected Editor SDK tool evidence.")
        if sdk_files:
            require(target == self.producer, "Editor SDK generation must match the native Game host.")
            engine = install_sdk(self.producer + "-editor", build.work / "test-editor-sdk")
            for name, expected in entry["sdkFiles"].items():
                require(sha256(logical_path(engine, name)) == expected, f"Editor SDK tool differs from the producer: {name}")
            record["editorEngine"] = str(engine)
        write_json(self.record, record)
