# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    paths = {entry["path"]: host.file(entry) for entry in host.files("HostBinding")}
    for name in ("Common.modhost.cpp", "Common.modabi.cpp"):
        require(f"Host/Common/{name}" in paths, f"Missing concrete generated host source {name}")
    bridge = paths["Host/Common/Common.modhost.cpp"].read_text(encoding="utf-8-sig")
    require("RegisterType" in bridge and "AModTestActor" in bridge, "Host implementation did not register the actual type")


if __name__ == "__main__":
    main()
