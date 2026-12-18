# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import module_outputs
from Source.Infrastructure.Python.TestContext import TestContext, require


def main():
    context = TestContext()
    outputs = module_outputs(context, context.base_project_root(), "Common")
    require(outputs, "No compiled Common module for this target")
    for name in ("ModTestRuntimeHeader.cpp", "ModTestExtensionHeader.cpp"):
        require(
            any((path / f"{name}{suffix}").is_file() for path in outputs for suffix in (".obj", ".o")),
            f"Missing object from independent public-header translation unit {name}",
        )


if __name__ == "__main__":
    main()
