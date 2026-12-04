# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal


def main():
    host = HostArtifacts()
    branch = host.exports()["api/ue.common.modtestactor/applypositive"]
    expect_equal(branch["sourceErrorCodes"], {"MOD_ERROR_TEST_NONPOSITIVE": 0x30010001}, "Analyzed business error code")
    expect_equal(
        branch["signature"]["returns"], {"cppType": "int32", "kind": "Scalar"}, "Original scalar result contract"
    )


if __name__ == "__main__":
    main()
