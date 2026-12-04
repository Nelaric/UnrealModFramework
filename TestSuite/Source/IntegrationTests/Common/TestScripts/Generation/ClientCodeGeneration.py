# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    sources = host.files("ClientSource")
    expect_equal(len(sources), 1, "Generated client source count")
    client = host.file(sources[0]).read_text(encoding="utf-8-sig")
    abi = host.abi()
    for entry in abi["connections"]:
        require(
            all(entry[key] in client for key in ("connectSymbol", "disconnectSymbol", "releaseObjectSymbol")),
            f"Client source does not implement the declared connection: {entry}",
        )
    for api in abi["apis"]:
        require(api["symbol"] in client and api["slot"] in client, f"Generated client source is missing {api['id']}")


if __name__ == "__main__":
    main()
