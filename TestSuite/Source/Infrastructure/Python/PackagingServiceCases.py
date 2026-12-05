# Copyright (c) 2026 Nelaric Contributors
"""Shared packaging fixtures and local validation cases."""

import importlib
import sys
from contextlib import contextmanager

from .PackagingV5 import TARGET_NAMES, TARGETS, digest
from .TestContext import TestContext, expect_equal, require


def production(name):
    path = TestContext().root.parent / "ModRuntime/Packaging"
    if str(path) not in sys.path:
        sys.path.insert(0, str(path))
    return importlib.import_module(name)


@contextmanager
def rejects(diagnostic):
    try:
        yield
    except (ValueError, RuntimeError) as error:
        require(diagnostic in str(error), f"Expected {diagnostic!r}, got {error!s}")
    else:
        raise AssertionError(f"Accepted an invalid input. Expected {diagnostic!r}.")


def release_set(contract, backend="Pak"):
    common = {
        "format": "UMF.GameRelease",
        "schemaVersion": 2,
        "engineVersion": "5.6.1-123456+TestSuite",
        "sdkVersion": "1.0.0",
        "baseReleaseVersion": "fixture-1",
        "backend": backend,
        "cookConfiguration": "Development",
        "macTeamId": "",
        "sdkContractSha256": digest(contract),
        "contractHash": digest(b"contract"),
        "projectionHash": digest(b"projection"),
        "nativeABIHash": digest(b"native ABI"),
    }
    return {
        target.name: dict(
            common,
            targetPlatform=target.platform,
            targetArchitecture=target.architecture,
            cookPlatform=target.cook,
            cookInputsHash=digest(f"cook {target.name}".encode()),
            baseRegistrySha256=digest(f"registry {target.name}".encode()),
            sdkFingerprint=digest(f"SDK {target.name}".encode()),
        )
        for target in TARGETS
    }


def check_matrix():
    service = production("Service")
    expect_equal(tuple(service.targets()), TARGET_NAMES, "Required target identities")
    for spec in TARGETS:
        expect_equal(
            service.targets()[spec.name],
            (spec.platform, spec.architecture, spec.cook, spec.library),
            f"Production target definition for {spec.name}",
        )


def invalid_source(case):
    client = production("Submit")
    payload = {"path": "Content/Probe.uasset", "size": 1, "sha256": digest(b"a")}
    native = dict(payload, path="Native/Extension.dll")
    rows, message = {
        "Binary": ([payload, native], "Expected native C/C++ source"),
        "CaseCollision": ([payload, dict(payload, path="Content/probe.uasset")], "Duplicate source"),
        "Oversize": ([dict(payload, size=(64 << 30) + 1)], "Oversized or incomplete source tree."),
        "Traversal": ([dict(payload, path="Content/../Fixture.uasset")], "Unsafe path"),
    }[case]
    with rejects(message):
        client.source_inventory(rows)
