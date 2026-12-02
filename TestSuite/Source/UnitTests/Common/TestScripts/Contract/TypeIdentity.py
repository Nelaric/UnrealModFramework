# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    types = host.contract("modcontract")["types"]
    actor = next(item for item in types if item["cppName"] == "AModTestActor")
    expect_equal(actor["typeId"], "ue.common.modtestactor", "Derived Unreal reflection identity")
    expect_equal(actor["scope"], "World", "Inferred Actor scope")


if __name__ == "__main__":
    main()
