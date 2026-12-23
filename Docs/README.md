<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# UnrealModFramework documentation

[Project home](../README.md) · [FAQ](FAQ.md) · [Glossary](Glossary.md) · [Troubleshooting](Troubleshooting.md)

UMF lets a game expose selected operations and load compatible Mods. **The game team integrates the framework; the mod author installs the game's SDK.** Pick the path that matches what you have on hand.

## Start here

| I have… | First step | Continue with |
| --- | --- | --- |
| A game with Mod support | [Install and update community Mods](GettingStarted/Player.md) | [Discovery and loading](Troubleshooting.md#loading) · [Compatibility](Compatibility.md) |
| A UE game project | [Expose a scoreboard](GettingStarted/GameDeveloper.md) | [Game developer guide](GameDeveloperGuide.md) |
| An author SDK | [Make ScoreEcho](GettingStarted/ModAuthor.md) | [Mod author guide shipped in the SDK](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) |
| An API or setting to look up | [API overview](API/README.md) · [Generated reference](https://docs.nelaric.com/UnrealModFramework/API/) | [Configuration and metadata](Reference/Configuration.md) · [Files and tools](Reference/Tools.md) |
| A framework change | [Contributing](../CONTRIBUTING.md) | [Development and TestSuite](Development.md) · [Coding standards](CodingStandards/README.md) |

The game and author tutorials build around the same example operation. You can walk through both sides using two projects, or jump straight to the author side if the publisher already provides the matching SDK and a game build that fires the Hook.

## Find a task

- **Choose a version** — [Targets and limitations](Compatibility.md) · [Upgrade old integrations or native Mods](Migration.md)
- **Design gameplay** — [APIs, Hooks, and Events](GameDeveloperGuide.md#expose-capabilities-and-connect-gameplay) · [World ownership](Design.md#prepare-a-world-and-manage-its-lifetime) · [Saves and multiplayer](GameDeveloperGuide.md#persistence-and-multiplayer)
- **Replace a character mesh** — [Game-side setup](GameDeveloperGuide.md#runtime-bindings) · [Author paths and grants](../UnrealPlugins/ModExtensions_Convenience/README.md#author-asset-convention) · [Troubleshooting](Troubleshooting.md#gameplay)
- **Create content** — [Blueprint behavior](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#create-a-mod-behavior-blueprint) · [WASM C++](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#wasm) · [Lua scripts](../UnrealPlugins/ModExtensions_Lua/README.md) · [Assets and mount roots](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#assets-and-identity) · [Dependencies and services](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#declare-and-bind-extensions)
- **Release a game** — [Choose sources and grant access](Security.md) · [Configure distribution](GameDeveloperGuide.md#optional-distribution-extension) · [Publish a staged game](Reference/Tools.md#publish-a-staged-game)
- **Understand the implementation** — [Architecture and execution](Design.md) · [ModTool source](../UnrealPlugins/ModFramework/Tools/Source/README.md) · [Wasmtime packages](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.md) · [Commenting standard](Development/SourceComments.md)

## Match the documentation to your build

These docs match the checked-out revision. If you are on a released version, find it under [Releases](https://github.com/Nelaric/UnrealModFramework/releases), check out its Git tag, and read `Docs/README.md` there. For game-specific APIs and install rules, refer to the publisher's SDK and release notes.
