# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import verify_exporter
from Source.Infrastructure.Python.TestContext import TestContext


def main():
    context = TestContext()
    verify_exporter(context, context.base_project_root())


if __name__ == "__main__":
    main()
