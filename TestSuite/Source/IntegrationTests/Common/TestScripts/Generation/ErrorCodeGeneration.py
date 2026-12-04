# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    names = [header for header in host.files("SdkHeader") if header["path"].endswith(".moderrors.h")]
    expect_equal(len(names), 1, "Public generated error header")
    header = host.file(names[0]).read_text(encoding="utf-8-sig")
    require(
        "#define MOD_ERROR_TEST_NONPOSITIVE 0x30010001u" in header, "Generated header lost the declared business code"
    )


if __name__ == "__main__":
    main()
