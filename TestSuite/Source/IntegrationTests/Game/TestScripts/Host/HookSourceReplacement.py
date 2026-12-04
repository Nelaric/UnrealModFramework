# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, sha256
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    generated, witness = host.hook_sources()
    host.context.built_host()
    objects = host.hook_objects()
    require(len(objects) == 1, f"Expected one actual Hook compile object, got {objects}")
    entry = objects[0]
    expect_equal(entry["generatedHash"], sha256(generated), "Compile action replacement source")
    obj = Path(entry["object"]).resolve(strict=True)
    expect_equal(entry["objectHash"], sha256(obj), "Actual object used for link")
    require(
        witness.encode("ascii") in obj.read_bytes(), "The compiled object is missing the replacement source witness"
    )


if __name__ == "__main__":
    main()
