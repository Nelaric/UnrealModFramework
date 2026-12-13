# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import editor_modules, module_graph
from Source.Infrastructure.Python.TestContext import TestContext, expect_equal, require


def main():
    context = TestContext()
    modules = module_graph(context, context.project)
    require(
        {"ModAPI", "ModEnv", "ModBP", "ModWASM", "ModLoader", "ExportMetadata", "Common", "Infrastructure"}
        <= modules.keys(),
        "Runtime modules are missing from the real UBT Game graph",
    )
    expect_equal(sorted(editor_modules(context) & modules.keys()), [], "No Editor modules in the Game dependency graph")


if __name__ == "__main__":
    main()
