# Copyright (c) 2026 Nelaric Contributors
import mmap
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    image = next(entry for entry in host.link_receipt()["binaries"] if entry["ownerModule"] == "Common")
    witness = f"UMF_HostBinding_Common_{host.manifest['generationId']}"
    expect_equal(image["linkWitness"], witness, "MBT recorded the actual generation's registration anchor")
    with Path(image["path"]).open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as binary:
        require(binary.find(witness.encode("ascii")) >= 0, "Registration anchor missing from final Game image")


if __name__ == "__main__":
    main()
