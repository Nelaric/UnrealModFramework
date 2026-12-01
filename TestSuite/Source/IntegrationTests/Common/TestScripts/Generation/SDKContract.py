# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    contract = host.contract("sdkcontract")
    expect_equal(contract["format"], "UMF.SdkContract", "SDK contract identity")
    require(contract["status"] == "Complete",
            f"Expected: Complete SDK projection\nActual: {contract['status']} {contract.get('unsupportedAPIs', [])}")
    expect_equal(contract["contractHash"], host.manifest["contractHash"], "Host/SDK contract fingerprint")
    expect_equal(contract["nativeABIHash"], host.abi()["nativeABIHash"], "SDK refers to the real ABI")
    expect_equal(contract["unresolvedTypeCount"], 0, "All SDK input types resolved")


if __name__ == "__main__":
    main()
