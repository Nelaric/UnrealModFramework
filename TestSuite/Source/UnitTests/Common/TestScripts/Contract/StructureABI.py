# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, module_outputs
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    expected_id = "event/ue.common.modtestactor/payload-changed"
    event = next(entry for entry in host.contract("modcontract")["extensions"] if entry["id"] == expected_id)
    expect_equal(event["payload"]["kind"], "Struct", "Generated struct ABI")
    expect_equal(
        event["payload"]["layout"],
        "{Count:IntProperty;Amount:DoubleProperty;}",
        "Generated field order and scalar widths",
    )
    host.context.built_host()
    directories = module_outputs(host.context, host.project, "Common")
    require(
        any((path / f"ModTestWireABI.cpp{suffix}").is_file() for path in directories for suffix in (".obj", ".o")),
        "UBT did not compile the generated struct ABI layout and alignment assertions",
    )


if __name__ == "__main__":
    main()
