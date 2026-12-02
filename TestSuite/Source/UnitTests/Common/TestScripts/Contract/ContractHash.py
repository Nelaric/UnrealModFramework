# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, output_of, read_json, require


def main():
    from_path = HostArtifacts()
    sdk_contract = from_path.contract("sdkcontract")
    client_abi = from_path.abi()
    expected = from_path.manifest["contractHash"]
    expect_equal(sdk_contract["contractHash"], expected, "SDK contract refers to the same host contract hash")
    expect_equal(client_abi["contractHash"], expected, "Native ABI refers to the same host contract hash")
    require(len(expected) == 64 and any(char != "0" for char in expected), f"Invalid contract SHA-256: {expected}")


if __name__ == "__main__":
    main()
