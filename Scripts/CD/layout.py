# Copyright (c) 2026 Nelaric Contributors
"""Adapt the private staging tree for plugins with one precompiled host tool."""

import json
from pathlib import Path


def relocate(path: Path, old: str, new: str) -> None:
    """Move one known path reference without changing source encoding or line endings."""
    data = path.read_bytes()
    if data.count(old.encode()) != 1:
        raise ValueError(f"Unexpected layout in {path}: expected one reference to {old}")
    path.write_bytes(data.replace(old.encode(), new.encode()))


def prepare_tool(tools: Path) -> None:
    """Resolve licenses above Tools in the release and beside the tool in exported SDKs."""
    sdk = tools / "Source/SDK"
    for path, tool in (
        (sdk / "Packaging/SDKBuild.cpp", "Executable::ExecutablePath()"),
        (sdk / "Editor/EditorPackage.cpp", "Tool"),
    ):
        directory = f"{tool}.parent_path()"
        relocate(
            path,
            f'{directory} / "Licenses" / Name',
            f'({directory}.filename() == "Tools" ? {directory}.parent_path() : {directory}) / "Licenses" / Name',
        )


def host_command(platform: str, command: str) -> str:
    """Inline the prebuilt path while retaining the host override and analysis guards."""
    witness = " build capture-editor-inputs " in command or " build record-editor-build " in command
    if platform == "Win64":
        before, args = command.split(r'call "$(PluginDir)\Tools\RunHostTool.bat"')
        if witness:
            before += "if not defined UMF_SDK_CONTRACT_ROOT if not defined UMF_UBT_ANALYSIS "
        return (
            f'{before}if defined UMF_MOD_TOOL_EXECUTABLE ("%UMF_MOD_TOOL_EXECUTABLE%"{args}) '
            rf'else ("$(PluginDir)\Tools\ModTool.exe"{args})'
        )
    before, args = command.split('; then sh "$(PluginDir)/Tools/RunHostTool.sh"')
    if witness:
        before += ' && [ -z "$UMF_SDK_CONTRACT_ROOT$UMF_UBT_ANALYSIS" ]'
    return before + '; then "${UMF_MOD_TOOL_EXECUTABLE:-$(PluginDir)/Tools/ModTool}"' + args


def prepare_plugin(plugin: Path) -> None:
    """Point the staged UBT, UHT and Editor entry points at the release layout."""
    descriptor = plugin / "ModFramework.uplugin"
    fields = json.loads(descriptor.read_text(encoding="utf-8-sig"))
    for phase in ("PreBuildSteps", "PostBuildSteps"):
        for platform, commands in fields[phase].items():
            fields[phase][platform] = [host_command(platform, command) for command in commands]
    descriptor.write_text(json.dumps(fields, ensure_ascii=False, indent="\t") + "\n", encoding="utf-8", newline="\n")

    source = plugin / "Source"
    uht = source / "Runtime/Core/HAL/Private/UHT/ToolPlatform.cs"
    relocate(uht, '"Tools", "ThirdParty", "libclang"', '"ThirdParty", "libclang"')
    relocate(uht, '"Tools", "build", "ModTool", ExecutableName', '"Tools", ExecutableName')
    editor = source / "Editor/ModFrameworkEditor/Private/DevelopmentPluginBuild.cpp"
    relocate(editor, 'TEXT("build/ModTool/ModTool")', 'TEXT("ModTool")')
    rules = source / "Runtime/ExportMetadata/ExportMetadata.Build.cs"
    relocate(rules, 'tools, "build", "ModTool", "ModTool" + suffix', 'tools, "ModTool" + suffix')
    relocate(rules, 'tools, "verify_macho_hooks.py"', 'tools, "..", "Build", "verify_macho_hooks.py"')

    # The source launcher imports its implementation from Tools/Source, which is omitted here.
    verifier = plugin / "Tools/Source/Platform/Target/Binary/verify_macho_hooks.py"
    entry = plugin / "Build/verify_macho_hooks.py"
    entry.parent.mkdir(exist_ok=True)
    entry.write_bytes(verifier.read_bytes() + b'\n\nif __name__ == "__main__":\n    main()\n')
