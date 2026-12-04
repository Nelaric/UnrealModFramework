# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal


def main():
    abi = HostArtifacts().abi()
    expect_equal(abi["callingConvention"], "cdecl", "ABI calling convention")
    expect_equal(abi["pointerBits"], 64, "Native process ABI")
    api = {item["id"].rsplit("/", 1)[-1]: item for item in abi["apis"]}
    expect_equal(
        api["increase"]["signature"]["parameters"],
        ["uint64_t", "uint64_t", "int32_t", "int32_t*"],
        "Context, object, signed scalar and caller-owned result",
    )
    expect_equal(
        api["resetvalue"]["signature"]["parameters"],
        ["uint64_t", "uint64_t", "int32_t"],
        "Void result omits output storage",
    )
    expect_equal(api["increase"]["signature"]["returns"], "uint32_t", "Fixed-width status return")


if __name__ == "__main__":
    main()
