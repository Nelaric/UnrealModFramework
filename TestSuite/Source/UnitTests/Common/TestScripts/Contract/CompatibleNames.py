# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal


def main():
    host = HostArtifacts()
    api = host.exports()
    new = api["api/ue.common.modtestactor/increase"]
    old = api["api/ue.common.modtestactor/addvalue"]
    expect_equal(
        old["sourceSignatureHash"], new["sourceSignatureHash"], "Compatibility name preserves original signature"
    )
    expect_equal(old["policyHash"], new["policyHash"], "Compatibility name preserves caller policy")
    expect_equal(old["metadata"]["CompatibleNames"], ["AddValue"], "Former name carried into metadata")
    hooks = {item["id"]: item for item in host.contract("modcontract")["extensions"] if item["kind"] == "Hook"}
    for field in ("pre", "on", "post", "operations", "inputType", "resultType"):
        expect_equal(
            hooks["hook/ue.common.modtestactor/apply-delta"][field],
            hooks["hook/ue.common.modtestactor/change-value"][field],
            f"Hook alias {field}",
        )


if __name__ == "__main__":
    main()
