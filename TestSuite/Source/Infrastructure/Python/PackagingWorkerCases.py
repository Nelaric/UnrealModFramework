# Copyright (c) 2026 Nelaric Contributors
"""Worker preparation and dependency integrity tests with bounded local inputs."""

from pathlib import Path
from unittest.mock import patch

from .PackagingServiceCases import production, rejects, release_set
from .PackagingV5 import TARGETS, digest, encode
from .TestContext import expect_equal, require


def put(path, data=b"fixture"):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def provision_toolchain(damaged):
    worker = production("Worker")
    root = Path.cwd().resolve()
    target = TARGETS[0]
    project = put(root / "Game/Game.uproject", b"{}")
    bundle = root / "Bundle"
    bundle.mkdir()
    engine = root / "Engine"
    engine.mkdir()
    config = {
        "release": "fixture-1",
        "project": str(project),
        "engine": str(engine),
        "bundle": str(bundle),
        "mbt": str(put(root / "MBT")),
        "mdt": str(put(root / "MDT")),
    }
    compiler = root / "Toolchain/compiler"
    commands = []

    def invoke(argv, cwd):
        expect_equal(cwd, root / "Node", "Turnkey runs inside the worker workspace")
        commands.append(argv)
        if "Turnkey" in argv:
            expect_equal(
                argv[2:],
                ["Turnkey", "-command=VerifySdk", "-UpdateIfNeeded", "-unattended", f"-platform={target.platform}"],
                "Provisioning the required platform SDK",
            )
            require(not compiler.exists(), "The worker had a pre-installed test compiler")
            if damaged:
                raise RuntimeError("Turnkey failed: fixture platform SDK integrity check rejected the dependency.")
            put(compiler)

    def choose(_engine, _target):
        require(compiler.is_file(), "The worker looked for the compiler before running Turnkey")
        return compiler, {}, [], []

    with (
        patch.object(worker, "run", side_effect=invoke),
        patch.object(worker, "uat", return_value=["dotnet", "uat"]),
        patch.object(worker, "recipe", side_effect=choose) as recipe,
        patch.object(worker, "mirror", side_effect=RuntimeError("Fixture stopped before UE build")) as mirror,
    ):
        with rejects("SDK integrity check rejected" if damaged else "Fixture stopped before UE build"):
            worker.prepare_node(config, root / "Node", target.name)
    expect_equal(commands[0], [Path(config["mdt"]), "inspect", "--bundle", bundle], "SDK checked before Turnkey")
    expect_equal((recipe.call_count, mirror.call_count), (0, 0) if damaged else (1, 1), "Worker preparation boundary")
    require(not list(root.rglob("GameRelease.json")), "A failed worker setup published a release")


def stale_inputs(field):
    worker = production("Worker")
    root = Path.cwd()
    target = TARGETS[0]
    contract = encode({"format": "UMF.SdkContract", "status": "Complete"})
    game = release_set(digest(b"isolated fixture key"), contract)[target.name]
    project = put(root / "Template/TestSuite.uproject", b"{}")
    engine = root / "Engine"
    kit = root / "Kit"
    registry = kit / "Releases" / game["baseReleaseVersion"] / game["cookPlatform"]
    native = kit / "Native"
    inputs = {
        "Editor": put(engine / "Binaries/Editor"),
        "UAT": put(engine / "Binaries/AutomationTool.dll"),
        "EngineVersion": put(engine / "Build/Build.version"),
        "Compiler": put(engine / "compiler"),
        "Template": put(project.parent / "Content/Probe.uasset"),
        "Registry": put(registry / "AssetRegistry.bin"),
        "SDKContract": put(kit / "SdkContract.json", contract),
        "Headers": put(native / "ABI.h"),
    }
    game["baseRegistrySha256"] = digest(inputs["Registry"].read_bytes())
    config = {"engine": str(engine), "project": project.name}
    with (
        patch.object(worker, "editor", return_value=inputs["Editor"]),
        patch.object(worker, "uat", return_value=["dotnet", inputs["UAT"]]),
        patch.object(worker, "recipe", return_value=(inputs["Compiler"], {}, [], [])),
    ):
        game["cookInputsHash"] = worker.cook_inputs(engine, project, registry, native, inputs["Compiler"])
        worker.check_inputs(root, config, game, target.name)
        inputs[field].write_bytes(b"different bytes")
        with rejects(f"{target.name}: stale engine, native toolchain, Game cook template or release inputs."):
            worker.check_inputs(root, config, game, target.name)


def changed_compiler():
    toolchain = production("Toolchain")
    work = Path.cwd()
    compiler = put(work / "compiler", b"changed compiler")
    with (
        patch.object(toolchain, "recipe", return_value=(compiler, {}, [], [])),
        patch.object(toolchain, "run", side_effect=AssertionError("Ran a modified compiler")),
    ):
        with rejects("The published native compiler changed."):
            toolchain.compile_extension(
                {"engine": str(work), "compilerHash": digest(b"approved compiler")},
                ("Win64", "x64", "Windows", ".dll"),
                work / "Native",
                work / "Include",
                work / "Payload/Native/Extension.dll",
                work,
            )
    require(not (work / "Payload").exists(), "The changed compiler created publishable output")
