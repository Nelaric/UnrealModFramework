# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.ExportScan import declarations
from Source.Infrastructure.Python.TestContext import expect_equal


def main():
    exports = declarations("""
    struct Probe {
        MOD_EXPORT_HOOK(NoPre) int A(int X);
        MOD_EXPORT_HOOK(NoOn) int B(int X);
        MOD_EXPORT_HOOK(NoPost) int C(int X);
        MOD_EXPORT_HOOK(NoPost, NoPre, NoOn) int D(int X);
    };
    """)
    expect_equal(
        [(item["Metadata"]["AllowedStages"], item["Metadata"]["AllowedOperations"]) for item in exports],
        [
            (["On", "Post"], ["Replace"]),
            (["Pre", "Post"], ["ModifyInputs", "Cancel"]),
            (["Pre", "On"], ["ModifyInputs", "Cancel", "Replace"]),
            ([], []),
        ],
        "Stage and operation policy",
    )


if __name__ == "__main__":
    main()
