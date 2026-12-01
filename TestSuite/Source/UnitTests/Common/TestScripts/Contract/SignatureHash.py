# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, output_of, read_json, require


def main():
    host = HostArtifacts()
    apis = {entry["id"].rsplit("/", 1)[-1]: entry for entry in host.abi()["apis"]}
    expect_equal(apis["increase"]["signatureHash"], apis["addvalue"]["signatureHash"],
                 "Compatible names preserve the native ABI signature")
    values = {apis[name]["signatureHash"] for name in ("increase", "getvalue", "readother", "resetvalue")}
    expect_equal(len(values), 4, "Distinct native signatures have distinct hashes")
    require(all(len(value) == 64 for value in values), "Native signatures are not identified by SHA-256")


if __name__ == "__main__":
    main()
