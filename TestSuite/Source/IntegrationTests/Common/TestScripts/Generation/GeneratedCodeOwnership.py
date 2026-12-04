# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal


def main():
    host = HostArtifacts()
    units = host.manifest["compilationUnits"]
    by_role = {}
    for entry in units:
        by_role.setdefault(entry["role"], set()).add(entry["ownerModule"])
    expect_equal(
        by_role,
        {
            "HostBinding": {"Common"},
            "CompileVerification": {"Common"},
            "ClientSource": {host.abi()["clientOwnerModule"]},
        },
        "Compiled unit ownership",
    )
    expect_equal({api["ownerModule"] for api in host.abi()["apis"]}, {"Common"}, "ABI descriptor owner")


if __name__ == "__main__":
    main()
