# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, require_binary


def main():
    host = HostArtifacts()
    for owner in host.link_receipt()["binaries"]:
        require_binary(host.context, Path(owner["path"]), owner["kind"])


if __name__ == "__main__":
    main()
