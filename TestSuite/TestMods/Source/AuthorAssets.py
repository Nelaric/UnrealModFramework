# Copyright (c) 2026 Nelaric Contributors
"""Run inside the test authoring Editor with the content plugin descriptors already installed."""

import os
from pathlib import Path

import unreal


def create(plugin, name, parent, data=False):
    package = "/" + plugin
    dest = package + "/" + name
    cls = unreal.load_class(None, parent)
    if not cls:
        raise RuntimeError(f"Cannot load test host class {parent}")
    if unreal.EditorAssetLibrary.does_asset_exist(dest):
        raise RuntimeError(f"Fixture destination already exists: {dest}. Use a clean authoring project.")
    if data:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property("data_asset_class", cls)
    else:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property("parent_class", cls)
    asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, package, cls if data else unreal.Blueprint, factory
    )
    if not asset:
        raise RuntimeError(f"Failed to create {dest}")
    if not data:
        unreal.BlueprintEditorLibrary.compile_blueprint(asset)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Failed to save {dest}")


for plugin in ("ModA", "ModB", "ModC"):
    create(plugin, "BP_CookMarker", "/Script/Engine.Actor")
for plugin in ("Provider", "Consumer"):
    create(plugin, "BP_Lifecycle", "/Script/Common.ModTestPackageInstance")
for plugin, names in (
    ("Catalog", ("BP_Provided", "BP_Reject")),
    ("Overlay", ("BP_Replacement",)),
    ("Rival", ("BP_Rival",)),
):
    for name in names:
        create(plugin, name, "/Script/Engine.Actor")
for plugin in ("Patch", "BrokenPatch", "DependentPatch"):
    create(plugin, "BP_Actor", "/Script/Common.ModTestPatchActor")
create("Patch", "BP_Component", "/Script/Engine.SceneComponent")
create("Patch", "DA_Score", "/Script/Common.ModTestPatchData", data=True)
create("ContentOnly", "DA_Content", "/Script/Common.ModTestPatchData", data=True)
if marker := os.environ.get("UMF_TEST_AUTHORED"):
    Path(marker).write_text("Authored TestSuite assets\n", encoding="utf-8")
