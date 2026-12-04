# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, read_json, require


def main():
    host = HostArtifacts()
    entries = read_json(host.output / "Diagnostics/TestSuite.sources.json")
    increase = next(entry for entry in entries if entry["exportId"] == "api/ue.common.modtestactor/increase")
    expect_equal(increase["module"], "Common", "AST declaration owner")
    require("AModTestActor::Increase" in increase["sourceSignature"], f"Wrong matched C++ member: {increase}")
    source = host.project / "Source/Common/Public/ModTestActor.h"
    declared = source.read_text(encoding="utf-8-sig").splitlines()[increase["line"] - 1]
    require(
        "MOD_EXPORT_API" in declared, f"AST generation location does not point to the declaration marker: {increase}"
    )


if __name__ == "__main__":
    main()
