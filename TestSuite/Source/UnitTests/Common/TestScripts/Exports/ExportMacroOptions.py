# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.ExportScan import declarations
from Source.Infrastructure.Python.TestContext import expect_equal


def main():
    exports = declarations("""
    struct Probe {
        MOD_EXPORT_API(ExportVersion = "2.3.4", CompatibleNames = ("OldRead"))
        int Read() const;
        MOD_EXPORT_EVENT(PublishRule = NextTick, UnsubscribeRule = Immediate, HostEndpoint = Endpoint)
        void Changed(int Input);
    };
    """)
    api, event = (entry["Metadata"] for entry in exports)
    expect_equal(api["ExportVersion"], "2.3.4", "Explicit API version")
    expect_equal(api["CompatibleNames"], ["OldRead"], "Explicit former API name")
    expect_equal(event["PublishRule"], "NextTick", "Explicit queued delivery")
    expect_equal(event["UnsubscribeRule"], "Immediate", "Explicit unsubscription behavior")
    expect_equal(event["HostEndpoint"], "Endpoint", "Explicit publication endpoint")


if __name__ == "__main__":
    main()
