# Copyright (c) 2026 Nelaric Contributors
import json
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import read_json, require, run


def main():
    host = HostArtifacts()
    context = host.context
    target, _ = context.target_receipt(context.root)
    watch = read_json(host.host_target / "watch.json")
    watch["project"] = str(context.project)
    watch["generatedManifest"] = str(host.output / "TestSuite.generated-artifacts.json")
    local = Path.cwd() / "watch.json"
    local.write_text(json.dumps(watch), encoding="utf-8")
    process = run(
        context.tool_command("ModBuildTool", "finalize-ue-target", "--contexts", local, "--ue-target-receipt", target)
    )
    witness = f"UMF_HostBinding_Common_{host.manifest['generationId']}"
    require(
        process.returncode != 0 and witness in process.stdout,
        f"Expected: missing registration witness {witness}\nActual: {process.stdout}",
    )
    require(
        not (local.parent / "host-link.json").exists(), "A link receipt was published for a binary lacking host exports"
    )


if __name__ == "__main__":
    main()
