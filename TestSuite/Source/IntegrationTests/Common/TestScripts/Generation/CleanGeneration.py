# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, output_of, read_json, require


def main():
    host = HostArtifacts()
    destination = Path.cwd() / "Clean"
    output_of(host.replay(destination), "Generate using the actual target input in a clean directory")
    manifest = read_json(destination / "TestSuite.generated-artifacts.json")
    for field in ("contractHash", "projectionHash", "nativeABIHash"):
        expect_equal(manifest[field], host.manifest[field], f"Clean generation preserves {field}")
    expect_equal({entry["path"]: entry["contentHash"] for entry in manifest["generatedFiles"]},
                 {entry["path"]: entry["contentHash"] for entry in host.manifest["generatedFiles"]},
                 "Clean generation emits the same files from the same real UBT inputs")


if __name__ == "__main__":
    main()
