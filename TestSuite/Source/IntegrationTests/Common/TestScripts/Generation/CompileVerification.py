# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, module_outputs
from Source.Infrastructure.Python.TestContext import require


def main():
    host = HostArtifacts()
    host.context.built_host()
    expected = {
        Path(entry["source"]).name
        for entry in host.manifest["compilationUnits"]
        if entry["role"] == "CompileVerification"
    }
    require(expected == {"Common.modverify.cpp"}, f"Expected actual compile-verification input, got {expected}")
    marker = "Common.modverify.umfhost.cpp"
    for directory in module_outputs(host.context, host.project, "Common"):
        for source in directory.glob("Module.Common*.gen.cpp"):
            if marker in source.read_text(encoding="utf-8-sig"):
                require(
                    any(Path(f"{source}{suffix}").is_file() for suffix in (".obj", ".o")),
                    f"Missing compiled verification unity object: {source}",
                )
                return
        if any((directory / f"{marker}{suffix}").is_file() for suffix in (".obj", ".o")):
            return
    raise AssertionError("No compiled object for Common's UHT verification translation unit")


if __name__ == "__main__":
    main()
