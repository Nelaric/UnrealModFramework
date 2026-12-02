# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, sha256
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    receipt = host.link_receipt()
    for owner in receipt["binaries"]:
        binary = Path(owner["path"]).resolve(strict=True)
        require(binary.is_relative_to(host.project), f"Linked binary is outside the isolated Game host: {binary}")
        expect_equal(sha256(binary), owner["contentHash"], f"Linked binary bytes for {owner['ownerModule']}")


if __name__ == "__main__":
    main()
