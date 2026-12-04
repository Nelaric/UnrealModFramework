# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.ExportScan import scan
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    cases = (
        ("MOD_EXPORT_API(Unknown = World)", "unknown field 'Unknown'"),
        ("MOD_EXPORT_API(CompatibleNames = (), CompatibleNames = ())", "duplicate field 'CompatibleNames'"),
        ("MOD_EXPORT_HOOK(NoPre, NoPre)", "duplicate field 'NoPre'"),
        ('MOD_EXPORT_EVENT(HostCommitPayload = "Commit")', "'HostCommitPayload' requires 'HostEndpoint'"),
    )
    for index, (marker, expected) in enumerate(cases):
        result = scan(marker + "\nint Probe(int Input);\n", f"Invalid{index}")
        expect_equal(result.returncode, 1, marker)
        require(
            "Probe.h" in result.stdout and expected in result.stdout, f"Expected: {expected}\nActual: {result.stdout}"
        )


if __name__ == "__main__":
    main()
