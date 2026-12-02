# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import TestContext, require_binary
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    context = TestContext()
    _, receipt = context.target_receipt(context.root)
    binary = context.product(context.root, receipt["Launch"])
    require_binary(context, binary, "Executable")


if __name__ == "__main__":
    main()
