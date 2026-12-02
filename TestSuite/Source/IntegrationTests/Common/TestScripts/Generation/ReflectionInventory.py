# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, read_json


def main():
    host = HostArtifacts()
    reflection = read_json(host.host_target / "BuildInput.json")["reflection"]
    common = {entry["cpp"]: entry for entry in reflection if entry["module"] == "Common"}
    for name in ("ModTestActor", "ModTestDerivedActor"):
        entry = common["A" + name]
        expect_equal(entry["path"], "/Script/Common." + name, "Actual UHT reflected type path")
        expect_equal(entry["file"].replace("\\", "/").rsplit("/", 1)[-1], "ModTestActor.h", "Reflected input header")


if __name__ == "__main__":
    main()
