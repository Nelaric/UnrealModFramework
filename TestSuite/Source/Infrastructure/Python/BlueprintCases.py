# Copyright (c) 2026 Nelaric Contributors
"""Use a saved Kismet asset and the real editor metadata -> MHT -> native bridge pipeline."""

import os
import shutil
import tempfile
from pathlib import Path

from .Automation import check_case, run_automation
from .TestContext import TestContext, expect_equal, output_of, read_json, require

TYPE = "testsuite.blueprint.probe"
ASSET = "/Game/UMFTests/BP_ContractProbe"
IDS = [f"api/{TYPE}/{i:032x}" for i in range(1, 5)]


def link_authoring_fixture(ctx, plugin):
    fixture = plugin / "Source/Editor/BlueprintIntegration/Private/TestSuiteAsset.cpp"
    fixture.hardlink_to(ctx.root / "Source/Infrastructure/Fixtures/BlueprintAsset.cpp.in")
    return fixture


def authoring_plugins(ctx, root):
    """Expose the private Blueprint fixture only in the authoring build."""
    plugin = root / "ModFramework"
    plugin.mkdir()
    (plugin / "ModFramework.uplugin").hardlink_to(ctx.plugin / "ModFramework.uplugin")
    if os.name == "nt":
        import _winapi

        _winapi.CreateJunction(str(ctx.plugin / "Tools"), str(plugin / "Tools"))
    else:
        (plugin / "Tools").symlink_to(ctx.plugin / "Tools", target_is_directory=True)

    # Metadata validation resolves directory links. Hard links keep inputs under the
    # declared plugin root while the extra private translation unit stays isolated.
    for tree in ("Config", "Resources", "ThirdParty", "Source"):
        for source, directories, files in (ctx.plugin / tree).walk():
            directories[:] = [name for name in directories if name not in {"obj", "Intermediate", "Binaries", ".cache"}]
            destination = plugin / source.relative_to(ctx.plugin)
            destination.mkdir()
            for name in files:
                if not name.endswith(".ubtplugin.csproj.props"):
                    (destination / name).hardlink_to(source / name)
    link_authoring_fixture(ctx, plugin)


def author_blueprint(ctx, content):
    env = {**os.environ, "UMF_TEST_BP_DEST": str(content)}
    if os.environ.get("CI_SHARED_EDITOR") == "true" and ctx.platform == "Linux":
        run_automation(ctx, ctx.built_host() / ctx.project.name, "Authoring", env)
        return

    # Keep the hard links on the repository volume even if the system temp folder is elsewhere.
    intermediate = ctx.root / "Intermediate"
    intermediate.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=intermediate, prefix="bp-") as plugins:
        authoring_plugins(ctx, Path(plugins))
        authoring = ctx.stage_host(content.parent, exports=False, plugin_root=Path(plugins))
        output_of(ctx.ubt(authoring), "Build the isolated Blueprint authoring Editor")
        run_automation(ctx, authoring, "Authoring", env)


def prepare_blueprint(ctx):
    # Keep saved assets outside the shared host's metadata inputs.
    content = ctx.run_dir / "BlueprintAuthoring/Content"
    author_blueprint(ctx, content)
    results = read_json(ctx.run_dir / "Automation-Authoring/Report/index.json")["tests"]
    case = "Nelaric.TestSuite.Authoring.BlueprintAsset"
    check_case(case, [r for r in results if r["fullTestPath"] == case])
    require((content / "UMFTests/BP_ContractProbe.uasset").is_file(), "Missing authored Kismet package")

    # UBT can reuse objects compiled before the __has_include guards saw the probe and export headers.
    # Give the test host its own intermediates and stage all inputs before its first build.
    root = ctx.run_dir / "BlueprintHost"
    project = ctx.stage_host(root)
    shutil.copytree(content / "UMFTests", root / "Content/UMFTests")
    (root / "Source/Common/Public/ModTestBlueprintProbeReady.h").write_text("#pragma once\n", encoding="utf-8")
    process = ctx.ubt(project, f"-Log={ctx.run_dir / 'blueprint-host.ubt.log'}")
    (ctx.run_dir / "blueprint-host.log").write_text(process.stdout, encoding="utf-8")
    output_of(process, "Build the host from the saved Blueprint")


def snapshot(ctx):
    base = ctx.run_dir / "BlueprintHost/Intermediate/ModTools/ModHeaderTool"
    request = base / "HostTargets" / ctx.variant / "GenerationRequest.json"
    if not request.is_file():
        ctx.require_stage("BlueprintHost")
    snap = Path(read_json(request)["blueprintSnapshot"])
    if not snap.is_file():
        ctx.require_stage("BlueprintHost")
    return read_json(snap), base / "Generated" / ctx.variant


def read_contract(ctx, out):
    file = out / "Contract/TestSuite.modcontract.json"
    if not file.is_file():
        ctx.require_stage("BlueprintHost")
    return read_json(file)


def run_blueprint(ctx):
    ctx.require_stage("BlueprintHost")
    _, out = snapshot(ctx)
    contract = read_contract(ctx, out)
    sig = next(t["callingTableHash"] for t in contract["types"] if t["typeId"] == TYPE)
    run_automation(
        ctx, ctx.run_dir / "BlueprintHost" / ctx.project.name, "Blueprint", {**os.environ, "UMF_TEST_BP_SIGNATURE": sig}
    )


def inspect_blueprint(case):
    ctx = TestContext()
    snap, out = snapshot(ctx)
    records = [t for t in snap["types"] if t["typeId"] == TYPE]
    expect_equal(len(records), 1, "Discover authored Blueprint exactly once")
    row = records[0]
    path = (ctx.run_dir / "BlueprintHost/Content/UMFTests/BP_ContractProbe.uasset").resolve(strict=True)
    require(
        Path(row["file"]).resolve() == path and ASSET in row["asset"] and row["class"].endswith("BP_ContractProbe_C"),
        f"Wrong Blueprint origin {row}",
    )
    if case == "BlueprintDiscovery":
        expect_equal(row["module"], "Common", "Author-selected host owner")
    elif case == "BlueprintSnapshot":
        expect_equal(
            (snap["format"], snap["schemaVersion"]), ("UMF.BlueprintExports", 0), "Blueprint snapshot protocol"
        )
        require(path in {Path(p).resolve(strict=True) for p in snap["inputs"]}, "Missing tracked uasset dependency")
        expect_equal(
            (len(row["apis"]), len(row["extensions"])), (4, 2), "Serialized API and connected extension points"
        )
    elif case in ("BlueprintHookExport", "BlueprintEventExport"):
        hook = case == "BlueprintHookExport"
        decl = next(e for e in row["extensions"] if e["hook"] == hook)
        expect_equal(decl["scalarProperty"], "IntProperty", "Connected scalar type")
        if hook:
            require(
                decl["pre"] and decl["post"] and decl["input"] == "Input", "Hook stages and original graph signature"
            )
        key = ("hook/" if hook else "event/") + f"{21 if hook else 22:032x}"
        ext = next(e for e in read_contract(ctx, out)["extensions"] if e["id"] == key)
        require(
            ext["signatureHash"] and ext["kind"].lower() == ("hook" if hook else "event"),
            f"Missing extension projection {ext}",
        )
    else:
        apis = {a["name"]: a for a in row["apis"]}
        echo = apis["Echo"]
        expect_equal(
            (echo["function"], echo["guid"].lower()),
            ("ModAPI_RenamedEcho", f"{1:032x}"),
            "Renamed function retained published API",
        )
        exports = {e["exportId"]: e for e in read_contract(ctx, out)["exports"]}
        if case == "BlueprintIdentity":
            require(
                IDS[0] in exports and all("renamedecho" not in k.lower() for k in exports),
                "Renaming changed the stable ID",
            )
        elif case == "BlueprintAPIExport":
            expect_equal(echo["permissions"], ["TestWrite"], "Authored call permission")
            expect_equal(
                [p["propertyClass"] for p in echo["parameters"]],
                ["IntProperty", "IntProperty"],
                "Scalar input and result",
            )
            require(all(k in exports for k in IDS), "Lost an authored API during generation")
        elif case == "BlueprintNativeProjection":
            manifest = read_json(out / "TestSuite.generated-artifacts.json")
            abi = read_json(out / manifest["clientABI"]["descriptor"])
            native = {e["id"]: e for e in abi["apis"]}
            for key in [*IDS, "api/ue.common.modtestactor/compute"]:
                require(key in native and key in exports, f"Missing cross-language ABI projection for {key}")
                require(
                    any(
                        s["exportId"] == key and s["symbol"] == native[key]["symbol"]
                        for s in manifest["requiredSymbols"]
                        if "exportId" in s
                    ),
                    f"No published native symbol for {key}",
                )
        else:
            raise ValueError(case)
