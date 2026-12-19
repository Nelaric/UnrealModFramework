# Copyright (c) 2026 Nelaric Contributors
"""Read the outputs of TestSuite UBT builds."""

import hashlib
import json
from pathlib import Path

from .TestContext import TestContext, expect_equal, output_of, read_json, require, run


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def verify_exporter(context, project):
    context.require_base_build(project)
    directory = project / "Intermediate/Build" / context.platform
    manifests = list(directory.rglob(f"{context.target}.uhtmanifest"))
    require(len(manifests) == 1, f"Expected one UHT manifest for {context.target} under {directory}: {manifests}")
    manifest = read_json(manifests[0])
    expect_equal(manifest["TargetName"], context.target, "UHT target")
    modules = {module["Name"]: module for module in manifest["Modules"]}
    require("ModEnv" in modules, "UHT is missing reflection module ModEnv")
    expected = {
        "ModAPIHostSubsystem.h",
        "ModExtensionSubsystem.h",
        "ModInstance.h",
        "ModInstanceSubSystem.h",
        "ModBehavior.h",
        "ModExtensionLibrary.h",
        "ModServiceLibrary.h",
    }
    public = {Path(header).name for header in modules["ModEnv"]["PublicHeaders"]}
    require(expected <= public, f"UHT is missing reflected headers in ModEnv: {sorted(expected - public)}")
    loader = {Path(header).name for header in modules.get("ModLoader", {}).get("PublicHeaders", [])}
    require(not loader & expected, f"ModLoader still owns ModEnv reflection: {sorted(loader & expected)}")
    # ModAPI supplies the C++ registry. Its reflected host subsystem belongs to ModEnv.
    if context.target_type == "Editor":
        _, receipt = context.target_receipt(project)
        libraries = {Path(item["Path"]).stem for item in receipt["BuildProducts"] if item["Type"] == "DynamicLibrary"}
        require(any(name.endswith("-ModAPI") for name in libraries), "Editor receipt is missing the ModAPI module")
    adapters = [
        Path(entry).resolve(strict=True)
        for entry in manifest["UhtPlugins"]
        if Path(entry).name == "ModFramework.Uht.dll"
    ]
    require(
        len(adapters) == 1 and adapters[0].is_relative_to(context.plugin.resolve(strict=True)),
        f"Expected the repository ModFramework UHT exporter, got {adapters}",
    )
    return manifest


def inspect_binary(context, binary, kind, architecture=None):
    cli_kind = {"Executable": "executable", "DynamicLibrary": "dynamic-library"}[kind]
    return run(
        context.tool_command(
            "build",
            "inspect-binary",
            "--file",
            binary,
            "--platform",
            context.platform,
            "--architecture",
            architecture or context.architecture,
            "--kind",
            cli_kind,
        )
    )


def require_binary(context, binary, kind):
    result = json.loads(output_of(inspect_binary(context, binary, kind), f"Inspect actual {kind}"))
    expect_equal(result["format"], "UMF.BinaryInspection", "Native inspection format")
    expect_equal(result["valid"], True, "Native binary inspected")
    expect_equal(Path(result["binary"]).resolve(), binary.resolve(), "Actual binary identity")
    expect_equal(result["contentHash"], sha256(binary), "Binary SHA-256")


def module_outputs(context, project, module):
    context.require_base_build(project)
    directory = project / "Intermediate/Build" / context.platform
    editor = context.target_type == "Editor"
    return [
        path
        for path in directory.rglob(module)
        if path.is_dir()
        and context.configuration in path.relative_to(directory).parts
        and ("UnrealEditor" in path.relative_to(directory).parts) == editor
    ]


def module_graph(context, project):
    path = context.run_dir / f"{project.parent.name}-{context.target}-modules.json"
    if not path.is_file():
        log = path.with_name(f"{path.stem}.ubt.log")
        output_of(
            context.ubt(project, "-Mode=JsonExport", f"-OutputFile={path}", f"-Log={log}"), "Export UBT module graph"
        )
    return read_json(path)["Modules"]


def editor_modules(context):
    return {"UnrealEd"} | {
        item["Name"]
        for name in ("ModFramework", "ModExtensions_Distribution")
        for item in read_json(context.plugin.parent / name / f"{name}.uplugin")["Modules"]
        if item["Type"] in {"Editor", "EditorNoCommandlet", "UncookedOnly"}
    }


class HostArtifacts:
    """Reads complete generation evidence for the current TestSuite variant.

    Cases request shared HostBuild preparation when the manifest is absent.
    File and link accessors cross-check the evidence against this generation.
    """

    def __init__(self):
        self.context = TestContext()
        self.project = (self.context.run_dir / "Host").resolve()
        parent = self.project / "Intermediate/ModTools/ModHeaderTool"
        self.output = parent / "Generated" / self.context.variant
        self.host_target = parent / "HostTargets" / self.context.variant
        manifest = self.output / f"{self.context.project.stem}.generated-artifacts.json"
        if not manifest.is_file():
            self.context.require_stage("HostBuild")
            raise AssertionError(f"The completed host build did not publish {manifest}")
        self.manifest = read_json(manifest)
        expect_equal(self.manifest["format"], "UMF.GeneratedArtifacts", "Actual MHT generation manifest")
        expect_equal(self.manifest["status"], "Complete", "Completed MHT generation")
        expect_equal(self.manifest.get("purpose", "Host"), "Host", "Host generation purpose")
        expect_equal(
            tuple(self.manifest[key] for key in ("target", "platform", "configuration", "architecture")),
            tuple(self.context.variant.parts),
            "Generated build variant",
        )

    def contract(self, suffix):
        return read_json(self.output / "Contract" / f"{self.context.project.stem}.{suffix}.json")

    def abi(self):
        return read_json(self.output / self.manifest["clientABI"]["descriptor"])

    def exports(self):
        return {entry["exportId"]: entry for entry in self.contract("modcontract")["exports"]}

    def replay(self, output):
        request = read_json(self.host_target / "GenerationRequest.json")
        request["outputDirectory"] = str(output)
        local_request = output.parent / f"{output.name}.request.json"
        local_request.write_text(json.dumps(request), encoding="utf-8")
        return run(self.context.tool_command("header", "generate", "--request", local_request))

    def files(self, role):
        files = [entry for entry in self.manifest["generatedFiles"] if entry["role"] == role]
        require(files, f"Generation did not produce any {role} artifacts")
        return files

    def file(self, entry):
        path = (self.output / entry["path"]).resolve(strict=True)
        require(path.is_relative_to(self.output) and path.is_file(), f"Invalid generated file path: {path}")
        expect_equal(sha256(path), entry["contentHash"], f"Generated bytes of {entry['path']}")
        return path

    def link_receipt(self):
        self.context.built_host()
        path, _ = self.context.target_receipt(self.project)
        link = read_json(self.host_target / "host-link.json")
        expect_equal(link["format"], "UMF.UbtHostLinkReceipt", "Native host link receipt")
        for field in (
            "target",
            "platform",
            "architecture",
            "configuration",
            "contractHash",
            "projectionHash",
            "generationId",
            "nativeABIHash",
        ):
            expect_equal(link[field], self.manifest[field], f"Linked generation {field}")
        expect_equal(Path(link["ueTargetReceipt"]["path"]).resolve(), path.resolve(), "Link receipt source")
        expect_equal(link["ueTargetReceipt"]["contentHash"], sha256(path), "Linked UBT target receipt SHA-256")
        require(any(entry["ownerModule"] == "Common" for entry in link["binaries"]), "No linked Common owner")
        return link

    def hook_objects(self):
        return read_json(self.context.run_dir / "HookObjects.json")["objects"]

    def hook_sources(self):
        document = read_json(self.output / "Diagnostics/HookSources.json")
        expect_equal(document["format"], "UMF.HookSourceMap", "MST Hook source map")
        units = document["units"]
        require(len(units) == 1 and units[0]["owner"] == "Common", f"Expected the Common Hook source unit: {units}")
        unit = units[0]
        source = Path(unit["source"]).resolve(strict=True)
        generated = (self.output / unit["generated"]).resolve(strict=True)
        expect_equal(source, self.project / "Source/Common/Private/ModTestActor.cpp", "Original Hook source")
        require(generated.is_relative_to(self.output), "Hook replacement is outside the generated output")
        expect_equal(sha256(source), unit["sourceHash"], "Original Hook source SHA-256")
        expect_equal(sha256(generated), unit["generatedHash"], "Replacement source SHA-256")
        return generated, unit["witness"]
