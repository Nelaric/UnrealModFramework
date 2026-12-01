# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, verify_exporter
from Source.Infrastructure.Python.TestContext import expect_equal, read_json, require


def main():
    host = HostArtifacts()
    project = host.context.built_host()
    require(project.is_relative_to(host.context.run_dir), "Expected a new target-local host workspace")
    verify_exporter(host.context, project)
    request = read_json(host.host_target / "GenerationRequest.json")
    for field in ("buildInput", "metadataOptions", "blueprintSnapshot"):
        require(Path(request[field]).resolve().is_relative_to(project), f"{field} came from outside this Game build")
    expect_equal(host.link_receipt()["target"], "TestSuite", "The current job linked the actual Game target")


if __name__ == "__main__":
    main()
