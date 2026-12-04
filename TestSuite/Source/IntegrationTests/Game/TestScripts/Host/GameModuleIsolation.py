# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, editor_modules, module_graph
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    host.context.built_host()
    modules = module_graph(host.context, host.project / host.context.project.name)
    require("Common" in modules, "Exporting Common module is missing from the linked Game host")
    expect_equal(
        sorted(editor_modules(host.context) & modules.keys()), [], "Managed Game build excludes Editor modules"
    )


if __name__ == "__main__":
    main()
