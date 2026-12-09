# Copyright (c) 2026 Nelaric Contributors
import json
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import read_json, require, run


def main():
    host = HostArtifacts()
    context = host.context
    context.built_host()
    _, receipt = context.target_receipt(host.project)
    receipt["Project"] = str(host.project / context.project.name)
    receipt["Configuration"] = "Shipping" if context.configuration != "Shipping" else "Development"
    watch = read_json(host.host_target / "watch.json")
    watch["project"] = receipt["Project"]
    watch["generatedManifest"] = str(host.output / "TestSuite.generated-artifacts.json")
    local = Path.cwd() / "watch.json"
    local.write_text(json.dumps(watch), encoding="utf-8")
    stale = Path.cwd() / "Stale.target"
    stale.write_text(json.dumps(receipt), encoding="utf-8")
    process = run(
        context.tool_command("ModBuildTool", "finalize-ue-target", "--contexts", local, "--ue-target-receipt", stale)
    )
    require(
        process.returncode != 0 and "The UBT receipt does not match the completed generation" in process.stdout,
        f"Expected: reject the mismatched target configuration\nActual: {process.stdout}",
    )
    require(not (local.parent / "host-link.json").exists(), "A mismatched receipt was finalized")


if __name__ == "__main__":
    main()
