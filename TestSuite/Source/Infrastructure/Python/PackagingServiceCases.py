# Copyright (c) 2026 Nelaric Contributors
"""Exercise the production submission and publication logic with controlled worker responses."""

import importlib
import io
import json
import os
import struct
import sys
from contextlib import contextmanager
from copy import deepcopy
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

from .PackagingV5 import (
    TARGET_NAMES,
    TARGETS,
    Archive,
    SigningIdentity,
    digest,
    encode,
    profile,
    set_profile,
    verify_signature,
)
from .TestContext import TestContext, expect_equal, read_json, require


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


def release_set(public_key, contract, backend="Pak"):
    common = {
        "format": "UMF.GameRelease",
        "schemaVersion": 2,
        "engineVersion": "5.6.1-123456+TestSuite",
        "sdkVersion": "1.0.0",
        "baseReleaseVersion": "fixture-1",
        "backend": backend,
        "cookConfiguration": "Development",
        "macTeamId": "",
        "buildPublicKey": public_key,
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


class PublisherProbe:
    def __init__(self, work, mode="Content"):
        self.work = work
        self.service = production("Service")
        self.client = production("Submit")
        self.identity = SigningIdentity(work / "Signing")
        resources = work / "Author/Plugins/ModDevelopmentSDKEditor/Resources"
        resources.mkdir(parents=True)
        self.resources = resources
        self.contracts = {"extensions": [{"id": "hook/probe", "signatureHash": digest(b"signature")}]}
        contract = encode(self.contracts)
        (resources / "SdkContract.json").write_bytes(contract)
        self.releases = release_set(self.identity.public_key, contract, "IoStore" if mode == "IoStore" else "Pak")
        self.catalog = {
            "key": str(self.identity.key),
            "nodes": {name: name for name in TARGET_NAMES},
            "releases": self.releases,
        }
        self.dispatched = []
        self.alter = None
        self.interrupt = False
        self.output = work / "Probe-1.0.0.mod"
        content = work / "Content"
        content.mkdir()
        (content / "Probe.uasset").write_bytes(b"opaque asset marker")
        native = work / "Native"
        self.mod = {
            "pluginName": "Probe",
            "version": "1.0.0",
            "engineVersion": self.releases[TARGET_NAMES[0]]["engineVersion"],
            "lifecycleClasses": ["/Probe/BP_Probe.BP_Probe_C"] if mode == "Blueprint" else [],
        }
        if mode == "Native":
            native.mkdir()
            (native / "Probe.cpp").write_text("int marker = 0;\n", encoding="ascii")
            self.mod["extensions"] = {
                "schemaVersion": 2,
                "contracts": [{"id": "hook/probe", "signature": self.contracts["extensions"][0]["signatureHash"]}],
            }
        self.job = {"mod": self.mod, "content": str(content), "native": str(native), "output": str(self.output)}
        self.request = work / "Request.json"

    @contextmanager
    def worker(self, name, request, _work):
        self.dispatched.append(name)
        spec = TARGETS[TARGET_NAMES.index(name)]
        with request.open("rb") as source:
            job = self.client.receive(source)
            expect_equal(job["target"], name, "Worker assignment")
            expect_equal(job["release"], self.releases[name], "Pinned worker release")
            for item in job["files"]:
                expected = (self.work / item["path"]).read_bytes()
                expect_equal(source.read(item["size"]), expected, "Same author snapshot on every worker")
                expect_equal(item["sha256"], digest(expected), "Source snapshot digest")
            expect_equal(source.read(1), b"", "Worker received only the immutable snapshot")
        logical = job["manifest"]
        expect_equal(logical["modId"], "probe", "Worker sees the shared Mod ID")
        expect_equal(logical["version"], self.mod["version"], "Worker sees the shared Mod version")
        expect_equal(logical["sourceSha256"], digest(encode(job["files"])), "Manifest binds the source inventory")
        prefix = f"Content/{spec.cook}/TestSuite/Plugins/Probe/Content/Probe"
        names = [prefix + ".pak"]
        if job["release"]["backend"] == "IoStore":
            names.extend([prefix + ".ucas", prefix + ".utoc"])
        if logical["native"]:
            names.append("Native/Extension" + spec.library)
        payloads = {path: f"{name}: {path}".encode() for path in names}
        group = {
            "entries": [{"path": path, "size": len(data), "sha256": digest(data)} for path, data in payloads.items()]
        }
        set_profile(group, {"release": job["release"], "manifestSha256": digest(encode(logical))})
        if self.alter:
            self.alter(name, group, payloads)
        response = io.BytesIO()
        self.client.frame(response, group)
        response.write(b"".join(payloads.values()))
        response.seek(0)
        yield response
        expect_equal(response.read(1), b"", "Service consumed the complete worker response")

    @contextmanager
    def gateway(self, _endpoint, request, _work):
        response = io.BytesIO()
        with (
            request.open("rb") as incoming,
            patch.object(sys, "stdin", SimpleNamespace(buffer=incoming)),
            patch.object(sys, "stdout", SimpleNamespace(buffer=response)),
        ):
            self.service.serve(self.work)
        wire = response.getvalue()
        if self.interrupt:
            wire = wire[:-13]
        yield io.BytesIO(wire)

    def submit(self):
        # Pin the full contract even when a test removes a target from the service catalog.
        service_id = digest(encode(self.releases))
        self.catalog["id"] = service_id
        (self.work / "Catalog.json").write_bytes(encode(self.catalog))
        (self.resources / "BuildService.json").write_bytes(
            encode(
                {
                    "id": service_id,
                    "sdkContractSha256": digest(encode(self.contracts)),
                    "endpoint": {"host": "localhost"},
                }
            )
        )
        self.request.write_bytes(encode(self.job))
        path = str(Path(self.identity.tool).parent) + os.pathsep + os.environ.get("PATH", "")
        with (
            patch.dict(os.environ, PATH=path),
            patch.object(self.client, "__file__", self.resources / "Submit.py"),
            patch.object(self.client, "remote", self.gateway),
            patch.object(self.service, "remote", self.worker),
        ):
            result = self.client.main(self.request)
        require(not list(self.work.glob("*.partial")), "The client left a work-in-progress output behind")
        return result, read_json(self.work / "Response.json")

    def succeeds(self):
        result, response = self.submit()
        expect_equal(result, 0, f"Production submission result {response}")
        expect_equal(self.dispatched, list(TARGET_NAMES), "One request dispatched once to every target")
        expect_equal(list(self.work.glob("*.mod")), [self.output], "One published archive")
        data = self.output.read_bytes()
        expect_equal((response["sha256"], response["size"]), (digest(data), len(data)), "Published artifact identity")
        archive = Archive.read(self.output)
        expect_equal(archive.verify_targets(), self.releases, "All target releases match the frozen catalog")
        archive.verify_payloads()
        manifest = json.loads(archive.manifest)
        expect_equal(manifest["lifecycleClasses"], self.mod["lifecycleClasses"], "Published lifecycle declaration")
        expect_equal(manifest["native"], (self.work / "Native").is_dir(), "Cooked and native source modes")
        verify_signature(self.output, self.identity.public_key, self.work / "Verify")
        # Distinct target bytes make accidental payload reuse fail even when two targets share a Cook platform.
        for name, group in zip(TARGET_NAMES, archive.groups, strict=True):
            for entry in group["entries"]:
                expect_equal(entry["sha256"], digest(f"{name}: {entry['path']}".encode()), f"Exact {name} payload")

    def fails(self, diagnostic):
        result, response = self.submit()
        expect_equal(result, 1, "Submission failure exit code")
        require(diagnostic in response.get("error", ""), f"Expected {diagnostic!r}, got {response}")
        require(not list(self.work.glob("*.mod")), "A failed request published a .mod file")


def check_matrix():
    service = production("Service")
    expect_equal(tuple(service.targets()), TARGET_NAMES, "Required target identities")
    for spec in TARGETS:
        expect_equal(
            service.targets()[spec.name],
            (spec.platform, spec.architecture, spec.cook, spec.library),
            f"Production target definition for {spec.name}",
        )


def publication_missing(*missing):
    service = production("Service")
    root = Path.cwd()
    nodes = {target: {} for target in TARGET_NAMES if target not in missing}
    with rejects("Supply a node for every required target."):
        service.publish({"nodes": nodes}, root / "Published")
    require(not (root / "Published").exists(), "An incomplete release published an author SDK")


def publication_unknown(name):
    service = production("Service")
    nodes = dict.fromkeys((*TARGET_NAMES, name), {})
    with rejects("Supply a node for every required target."):
        service.publish({"nodes": nodes}, Path.cwd() / "Published")
    require(not (Path.cwd() / "Published").exists(), "An illegal release published an author SDK")


def pipeline(mode):
    PublisherProbe(Path.cwd(), mode).succeeds()


def bad_release(field, value):
    probe = PublisherProbe(Path.cwd())
    name = TARGET_NAMES[-1]
    probe.releases[name][field] = value
    probe.fails(f"{name}: mixed release or SDK ({field}).")
    expect_equal(probe.dispatched, [], "Release mismatch rejected before cooking")


def bad_group(case, name=TARGET_NAMES[-1]):
    probe = PublisherProbe(Path.cwd(), "IoStore" if case == "UnpairedContainer" else "Content")

    def alter(target, group, payloads):
        if target != name:
            return
        if case == "WrongTarget":
            profile(group, release=probe.releases[TARGET_NAMES[-2]])
        elif case == "WrongIdentity":
            logical = json.loads(group["profile"])
            logical["manifestSha256"] = digest(b"another Mod or version")
            set_profile(group, logical)
        elif case == "UnsafeEntry":
            group["entries"][0]["path"] = "../Fixture.pak"
        elif case == "DuplicateEntry":
            group["entries"].append(deepcopy(group["entries"][0]))
        elif case == "EmptyGroup":
            group["entries"].clear()
        elif case == "UnpairedContainer":
            group["entries"].pop(1)
        elif case == "PayloadDigest":
            path = group["entries"][0]["path"]
            payloads[path] = b"x" * len(payloads[path])
        elif case == "WorkerFailure":
            raise ValueError("Fixture worker could not finish DLC Cook.")
        else:
            raise ValueError(case)

    diagnostic = {
        "WrongTarget": "Worker returned a different Mod or release.",
        "WrongIdentity": "Worker returned a different Mod or release.",
        "UnsafeEntry": "Unsafe path",
        "DuplicateEntry": "Invalid staged entry",
        "EmptyGroup": "Invalid staged entry count.",
        "UnpairedContainer": "Incomplete staged container set.",
        "PayloadDigest": "Corrupt transfer",
        "WorkerFailure": "Fixture worker could not finish DLC Cook.",
    }[case]
    probe.alter = alter
    probe.fails(f"{name}: {diagnostic}")
    expect_equal(
        probe.dispatched,
        list(TARGET_NAMES[: TARGET_NAMES.index(name) + 1]),
        "Publication stops at the rejected required target",
    )


def interrupted_publication():
    probe = PublisherProbe(Path.cwd())
    probe.interrupt = True
    probe.fails("Truncated payload.")
    expect_equal(probe.dispatched, list(TARGET_NAMES), "Interruption occurred during the full package transfer")
    probe.dispatched.clear()
    probe.interrupt = False
    probe.succeeds()


def reject_overrides():
    probe = PublisherProbe(Path.cwd())
    probe.mod["targets"] = [TARGET_NAMES[0]]
    probe.fails("Unsupported packaging inputs.")
    expect_equal(probe.dispatched, [], "Client target overrides never reached a worker")


def incomplete_catalog():
    probe = PublisherProbe(Path.cwd())
    probe.catalog["releases"] = {name: value for name, value in probe.releases.items() if name != TARGET_NAMES[-1]}
    probe.fails("The service does not match this SDK release.")
    expect_equal(probe.dispatched, [], "A stale catalog did not dispatch a build")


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


def oversized_protocol_frame():
    client = production("Submit")
    with rejects("Invalid protocol frame size."):
        client.receive(io.BytesIO(struct.pack("<I", (64 << 20) + 1)))


def changed_source_snapshot():
    probe = PublisherProbe(Path.cwd())
    original = probe.client.hash_file

    def change_after_hash(path):
        value = original(path)
        if path.name == "Probe.uasset":
            data = path.read_bytes()
            path.write_bytes(bytes([data[0] ^ 1]) + data[1:])
        return value

    with patch.object(probe.client, "hash_file", side_effect=change_after_hash):
        probe.fails("Source changed during submission: Content/Probe.uasset")
    expect_equal(probe.dispatched, [], "A changed source snapshot did not reach a worker")
