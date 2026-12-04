# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    entries = host.manifest["generatedFiles"]
    require(len(entries) > 0, "Empty host artifact manifest")
    expect_equal(len({entry["path"] for entry in entries}), len(entries), "Unique output paths")
    for entry in entries:
        host.file(entry)
    require(
        any(
            entry["kind"] == "Semantic" and entry["path"].endswith("ModTestActor.h")
            for entry in host.manifest["inputFiles"]
        ),
        "Manifest does not track the actual export declaration input",
    )


if __name__ == "__main__":
    main()
