# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.GenerationCases import changed_generation
from Source.Infrastructure.Python.TestContext import expect_equal, output_of, read_json, require


def main():
    host = HostArtifacts()
    destination = Path.cwd() / "Incremental"
    output_of(host.replay(destination), "Populate a fresh generated output")
    manifest_path = destination / "TestSuite.generated-artifacts.json"
    manifest = read_json(manifest_path)
    before = {entry["path"]: (destination / entry["path"]).stat().st_mtime_ns for entry in manifest["generatedFiles"]}
    output_of(host.replay(destination), "Repeat generation without changing its inputs")
    expect_equal(read_json(manifest_path), manifest, "Up-to-date generation preserves the manifest")
    after = {name: (destination / name).stat().st_mtime_ns for name in before}
    expect_equal(after, before, "Unchanged generation does not rewrite produced files")
    changed_generation()


if __name__ == "__main__":
    main()
