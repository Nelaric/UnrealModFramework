# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import require


def main():
    host = HostArtifacts()
    headers = [host.file(entry) for entry in host.files("SdkHeader")]
    names = {header.name for header in headers}
    require(
        any(name.endswith(".modabi.h") for name in names) and "ModExtensionABI.h" in names,
        f"Expected public ABI headers, got: {names}",
    )
    for header in headers:
        text = header.read_text(encoding="utf-8-sig")
        require(
            not any(term in text for term in ("ModTestActor.h", "UnrealEd.h", "/Private/", ".modcalls.h")),
            f"Private dependency escaped through {header.name}",
        )


if __name__ == "__main__":
    main()
