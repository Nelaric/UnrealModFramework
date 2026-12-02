# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, read_json


def main():
    host = HostArtifacts()
    link = host.link_receipt()
    rules = read_json(host.host_target / "Target.json")["target"]
    expect_equal(rules["linkType"], "Monolithic", "UBT Game target link type")
    _, target = host.context.target_receipt(host.project)
    launch = host.context.product(host.project, target["Launch"])
    for linked in link["binaries"]:
        expect_equal(linked["kind"], "Executable", "Monolithic owning binary type")
        expect_equal(Path(linked["path"]).resolve(), launch, "Generated Common code linked into the Game executable")


if __name__ == "__main__":
    main()
