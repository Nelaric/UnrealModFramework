# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import TestContext, require_binary
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    context = TestContext()
    _, receipt = context.target_receipt(context.root)
    expect_equal(receipt["TargetType"], "Game", "UBT produced the Game target")
    expect_equal(receipt["Architecture"], context.architecture, "Requested architecture")
    expect_equal(receipt["Platform"], context.platform, "Requested UBT platform")
    expect_equal(receipt["Configuration"], context.configuration, "Requested configuration")
    require(receipt["Project"].endswith("TestSuite.uproject"), "Game receipt belongs to another project")


if __name__ == "__main__":
    main()
