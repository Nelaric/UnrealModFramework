# Copyright (c) 2026 Nelaric Contributors
"""Acceptance cases using a licensed, real six-target publisher service."""

import json
from pathlib import Path

from .BuildEvidence import sha256
from .PackagingInputs import author_request, packaged_fixture, retain_package
from .PackagingV5 import Archive, TARGETS
from .TestContext import TestContext, expect_equal, output_of, require, run


def expect_full_packaging(name, backend="Pak"):
    context = TestContext()
    package = packaged_fixture(context, name, backend, fresh=True)
    archive = Archive.read(package)
    archive.verify_targets()
    manifest = json.loads(archive.manifest)
    expected_native = name == "ModA"
    for target, group, ranges in zip(TARGETS, archive.groups, archive.payloads, strict=True):
        entries = dict(zip((entry["path"] for entry in group["entries"]), ranges, strict=True))
        require(any(path.endswith(".pak") for path in entries), f"Missing cooked Pak for {target.name}")
        has_iostore = any(path.endswith(".utoc") for path in entries) and any(path.endswith(".ucas") for path in entries)
        expect_equal(has_iostore, backend == "IoStore", f"IoStore data for {target.name}")
        native = [path for path in entries if path.startswith("Native/")]
        expect_equal(native, ["Native/Extension" + target.library] if expected_native else [], f"Native image for {target.name}")
        if expected_native:
            binary = Path.cwd() / (target.name + target.library)
            with binary.open("xb") as stream:
                entries[native[0]].write(stream)
            command = [context.tool("ModBuildTool"), "inspect-extension", "--file", binary,
                       "--platform", target.platform, "--architecture", target.architecture]
            output_of(run(command), f"Inspect the built {target.name} native extension")
    expect_equal(manifest["native"], expected_native, "Published native declaration")
    retain_package(context, package, backend, name)
    print(f"Packaged {name} ({backend}) on the clean author image, complete archive SHA-256 {sha256(package)}")


def reject_author_target_override():
    context = TestContext()
    work = Path.cwd() / "Request"
    code, report, archive, _ = author_request(context, "Pak", "ContentOnly", work, extra={"targets": ["Win64-x64"]})
    expect_equal((code, report.get("status")), (1, "Failed"), "The real commandlet refused an unsupported target override")
    require("版本 5 Mod 打包请求" in report.get("error", ""), f"Unexpected packaging rejection: {report}")
    require(not archive.exists() and not list(work.glob("*.partial")), "A rejected request created a release artifact")
