# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.ExportScan import declarations
from Source.Infrastructure.Python.TestContext import expect_equal


def main():
    exports = declarations("""
    struct Probe {
        MOD_EXPORT_API() int Read() const;
        MOD_EXPORT_HOOK() int Change(int Input);
        MOD_EXPORT_EVENT() void Changed(int Input);
    };
    """)
    api, hook, event = exports
    expect_equal(
        [entry["Macro"] for entry in exports],
        ["MOD_EXPORT_API", "MOD_EXPORT_HOOK", "MOD_EXPORT_EVENT"],
        "Recognized parameterless declarations",
    )
    for key, expected in {"ExportVersion": "1.0.0", "Permissions": [], "Thread": "GameThread"}.items():
        expect_equal(api["Metadata"][key], expected, f"API default for {key}")
    expect_equal(hook["Metadata"]["AllowedStages"], ["Pre", "On", "Post"], "Default Hook stages")
    expect_equal(
        hook["Metadata"]["AllowedOperations"], ["ModifyInputs", "Cancel", "Replace"], "Default Hook operations"
    )
    expect_equal(event["Metadata"]["SourceScope"], "World", "Default Event scope")
    expect_equal(event["Metadata"]["PublishRule"], "Immediate", "Default Event delivery")


if __name__ == "__main__":
    main()
