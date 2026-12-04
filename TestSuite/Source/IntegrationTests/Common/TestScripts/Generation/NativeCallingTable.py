# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    abi = host.abi()
    expect_equal(len(abi["connections"]), 1, "One module-owned calling table")
    connection = abi["connections"][0]
    expect_equal(connection["ownerModule"], "Common", "Calling table owner")
    header = (host.output / abi["header"]).read_text(encoding="utf-8-sig")
    require(
        connection["tableType"] in header and connection["querySymbol"] in header,
        "Calling table declaration is missing",
    )
    slots = [api["slot"] for api in abi["apis"]]
    expect_equal(len(set(slots)), len(host.exports()), "One typed slot per exported entry, including aliases")
    require(all(slot in header for slot in slots), "Generated header does not declare every typed slot")


if __name__ == "__main__":
    main()
