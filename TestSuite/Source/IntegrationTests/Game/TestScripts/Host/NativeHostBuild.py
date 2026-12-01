# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    host.context.built_host()
    expect_equal(host.context.target_type, "Game", "Actual Game Target")
    kinds = {entry["kind"] for entry in host.contract("modcontract")["extensions"]}
    require(host.exports() and {"Hook", "Event"} <= kinds, "Game host did not generate all three kinds of C++ exports")
    require(host.link_receipt()["binaries"], "No actual Game host linked outputs")


if __name__ == "__main__":
    main()
