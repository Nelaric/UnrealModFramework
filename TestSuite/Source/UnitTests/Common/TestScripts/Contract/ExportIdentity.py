# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    contract = host.contract("modcontract")
    expected = {
        "api/ue.common.modtestactor/increase",
        "hook/ue.common.modtestactor/change-value",
        "event/ue.common.modtestactor/value-changed",
    }
    ids = [item["exportId"] for item in contract["exports"]] + [item["id"] for item in contract["extensions"]]
    require(expected <= set(ids), f"Expected public IDs: {expected}\nActual: {ids}")
    expect_equal(len(ids), len(set(ids)), "Unique generated API, Hook and Event IDs")
    require("hook/ue.common.modtestactor/unobserved-change" not in ids, "A disabled Hook leaked into the contract")


if __name__ == "__main__":
    main()
