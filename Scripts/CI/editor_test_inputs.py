# Copyright (c) 2026 Nelaric Contributors
"""Deliver verified test releases from the assigned Editor to the native Game jobs."""

import tempfile
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from development import PLATFORMS, TEST_PLATFORMS, json_object, require, sha256
from game_checkpoint import write_json
from test_mod_release import install_release, unpack_fixture, verify_stage
from testsuite_handoff import metadata_producer

ARTIFACT_DIRECTORY = "editor-test-inputs"
FIXTURE_DIRECTORY = "test-fixtures"


def archive_inputs(source, destination):
    with ZipFile(destination, "x", ZIP_DEFLATED, compresslevel=4) as archive:
        for path in sorted(source.rglob("*")):
            require(
                not path.is_symlink() and (path.is_file() or path.is_dir()), f"Unsupported Editor input file: {path}"
            )
            if path.is_file():
                archive.write(path, path.relative_to(source).as_posix())


class EditorTestInputs:
    """Publishes verified fixture archives for the assigned Game targets.

    Restore checks the Editor identity and per-target digest, verifies the
    staged release, then moves the files into a fresh consumer directory.
    """

    def __init__(self, handoff):
        self.handoff = handoff
        self.build = handoff.build
        self.producer = handoff.producer
        self.directory = self.build.work / ARTIFACT_DIRECTORY
        self.targets = tuple(key for key in TEST_PLATFORMS if metadata_producer(key) == self.producer)

    def export(self, pin):
        build = self.build
        require(
            build.target_type == "Editor" and self.handoff.platform == self.producer,
            "Only the assigned Editor can publish test inputs.",
        )
        self.directory.mkdir()
        targets = {}
        for target in self.targets:
            with tempfile.TemporaryDirectory(prefix="test-inputs-", dir=build.work) as work:
                root = Path(work)
                install_release(pin, target, root / "Packages" / "Pak")
                archive = self.directory / f"{target}.zip"
                archive_inputs(root, archive)
                targets[target] = sha256(archive)
        write_json(
            self.directory / "manifest.json",
            {"schemaVersion": 2, "identity": self.handoff.identity(self.producer + "-editor"), "targets": targets},
        )

    def restore(self):
        build = self.build
        target = self.handoff.platform
        require(build.target_type == "Game", "Editor test inputs can only be restored into a Game target.")
        manifest = json_object(self.directory / "manifest.json")
        require(
            manifest["schemaVersion"] == 2 and manifest["identity"] == self.handoff.identity(self.producer + "-editor"),
            "Editor test inputs belong to a different CI candidate, SDK, or producer.",
        )
        require(set(manifest["targets"]) == set(self.targets), "Editor did not describe every assigned Game target.")
        archive = self.directory / f"{target}.zip"
        require(
            archive.is_file() and not archive.is_symlink() and sha256(archive) == manifest["targets"][target],
            f"Editor test input archive integrity check failed for {target}.",
        )
        destination = build.work / FIXTURE_DIRECTORY
        require(not destination.exists(), f"Test fixture destination already exists: {destination}")
        with tempfile.TemporaryDirectory(prefix="restore-test-inputs-", dir=build.work) as work:
            incoming = Path(work) / "verified"
            incoming.mkdir()
            unpack_fixture(archive, incoming, {"Packages"}, "Editor test inputs")
            packages = incoming / "Packages" / "Pak"
            _, _, _, architecture, platform = PLATFORMS[target]
            verify_stage(packages / "Hosts" / platform / architecture, target)
            require(
                (packages / "PrebuiltMods" / "Assets.json").is_file(), "Editor test inputs are missing the Mod release."
            )
            # Publish the fixture directory only after its staged contents validate.
            incoming.rename(destination)
