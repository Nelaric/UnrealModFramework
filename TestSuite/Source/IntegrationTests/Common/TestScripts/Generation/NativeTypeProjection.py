# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require


def main():
    host = HostArtifacts()
    types = host.exports()
    actor_input = types["api/ue.common.modtestactor/readother"]["signature"]["parameters"][0]
    actor_result = types["api/ue.common.modtestactor/getself"]["signature"]["returns"]
    expect_equal(actor_input["kind"], "ObjectInput", "Object input projection")
    expect_equal(actor_input["cppType"], "const AModTestActor*", "Const preserved on source input")
    expect_equal(actor_input["ownership"], "Borrowed", "Object input is borrowed for one call")
    expect_equal(actor_result["typeId"], "ue.common.modtestactor", "Returned object projects the declared type")
    expect_equal(actor_result["kind"], "ObjectView", "Result projects a managed object view")


if __name__ == "__main__":
    main()
