# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import inspect_binary
from Source.Infrastructure.Python.TestContext import TestContext, expect_equal, require


def main():
    context = TestContext()
    _, receipt = context.target_receipt(context.root)
    binary = context.product(context.root, receipt["Launch"])
    wrong_architecture = "arm64" if context.architecture == "x64" else "x64"
    process = inspect_binary(context, binary, "Executable", wrong_architecture)
    expect_equal(process.returncode, 1, "MBT rejects the binary under an incompatible architecture")
    require(
        "architecture mismatch" in process.stdout, f"Expected: a target architecture mismatch\nActual: {process.stdout}"
    )


if __name__ == "__main__":
    main()
