# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, require

ACTOR = "ue.common.modtestactor"
INT = {"kind": "Scalar", "cppType": "int32"}
OBJECT = {"kind": "ObjectReference", "typeId": ACTOR}


def main():
    host = HostArtifacts()
    contract = host.contract("sdkcontract")
    expect_equal(contract["format"], "UMF.SdkContract", "SDK contract identity")
    require(
        contract["status"] == "Complete",
        f"Expected: Complete SDK projection\nActual: {contract['status']} {contract.get('unsupportedAPIs', [])}",
    )
    expect_equal(contract["contractHash"], host.manifest["contractHash"], "Host/SDK contract fingerprint")
    abi = host.abi()
    expect_equal(contract["nativeABIHash"], abi["nativeABIHash"], "SDK refers to the real ABI")
    expect_equal(contract["schemaVersion"], abi["schemaVersion"], "SDK and native descriptor versions agree")
    if contract["schemaVersion"] >= 4:
        require(
            not {"errorHeader", "errorCodeEncodingVersion"}.intersection(contract),
            "The SDK contract publishes an error-code header or encoding",
        )
        require(
            not {"statusCodes", "errorCodeEncodingVersion"}.intersection(abi),
            "The ABI descriptor publishes a global status table or error-code encoding",
        )
        require(
            all(not header["path"].endswith(".moderrors.h") for header in host.files("SdkHeader")),
            "The SDK published a generated error header",
        )
        require(
            all(not {"failureRule", "sourceErrorCodes"}.intersection(api) for api in contract["apis"]),
            "An SDK API exposes a generated failure policy or its source error codes",
        )
    expect_equal(contract["unresolvedTypeCount"], 0, "All SDK input types resolved")
    expect_equal(contract["unsupportedAPIs"], [], "No declared Actor API was discarded")
    signature_hooks = {f"hook/{ACTOR}/hook{arity}-{result}" for arity in range(5) for result in ("void", "value")}
    missing_hooks = signature_hooks - {entry["id"] for entry in contract["extensions"]}
    require(not missing_hooks, f"Missing shared Hook signature fixtures: {sorted(missing_hooks)}")
    types = {item["id"]: item for item in contract["types"]}
    actor = types[ACTOR]
    expect_equal(actor["kind"], "ObjectReference", "Public Actor reference")
    expected = {
        "GetValue": ([], INT, []),
        "Increase": ([INT], INT, ["TestWrite"]),
        "AddValue": ([INT], INT, ["TestWrite"]),
        "ResetValue": ([INT], {"kind": "Void"}, ["TestWrite"]),
        "ApplyPositive": ([INT], INT, ["TestWrite"]),
        "Compute": ([INT], INT, []),
        "ReadOther": ([OBJECT], INT, []),
        "GetSelf": ([], OBJECT, []),
    }
    entries = {entry["id"]: entry for entry in contract["apis"]}
    native = {entry["id"]: entry for entry in abi["apis"]}
    expect_equal(len(entries), len(contract["apis"]), "Unique SDK entries")
    for name, (parameters, result, permissions) in expected.items():
        identity = f"api/{ACTOR}/{name.lower()}"
        entry = entries[identity]
        expect_equal(
            (entry["name"], entry["scope"], entry["targetTypeId"]),
            (name, "World", ACTOR),
            f"{name} is callable on the World Actor reference",
        )
        expect_equal(entry["permissions"], permissions, f"{name} permissions")
        expect_equal(entry["thread"], "GameThread", f"{name} calling thread")
        expect_equal(entry["result"], result, f"{name} result")
        if name == "ReadOther":
            # A mod can pass a projected Actor without installing the game's C++ header.
            expect_equal(len(entry["parameters"]), 1, "One Actor input")
            argument = entry["parameters"][0]
            require(
                argument.get("kind") in {"ObjectInput", "ObjectReference"}
                and (argument.get("typeId") == ACTOR or argument.get("class") == actor["cppName"]),
                f"ReadOther must accept the public Actor projection: {argument}",
            )
            require("ModTestActor.h" not in argument.get("include", ""), "Private Actor header in the author SDK")
        else:
            expect_equal(entry["parameters"], parameters, f"{name} arguments")
        expect_equal(entry["signatureHash"], native[identity]["signatureHash"], f"{name} native signature")
        expect_equal(entry["native"]["symbol"], native[identity]["symbol"], f"{name} client entry point")


if __name__ == "__main__":
    main()
