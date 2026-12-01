# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, sha256
from Source.Infrastructure.Python.TestContext import expect_equal, read_json, require


def main():
    host = HostArtifacts()
    generated, witness = host.hook_sources()
    host.context.built_host()
    objects = read_json(host.project / "Intermediate/ModTools/HookBuild" / host.context.variant / "objects.json")
    require(len(objects) == 1, f"Expected one actual Hook compile object, got {objects}")
    entry = next(iter(objects.values()))
    expect_equal(entry["generatedHash"], sha256(generated), "Compile action replacement source")
    obj = Path(entry["object"]).resolve(strict=True)
    expect_equal(entry["objectHash"], sha256(obj), "Actual object used for link")
    require(witness.encode("ascii") in obj.read_bytes(), "The compiled object is missing the replacement source witness")


if __name__ == "__main__":
    main()
