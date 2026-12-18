<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# UnrealModFramework documentation

[Project home](../README.md) · [FAQ](FAQ.md) · [Glossary](Glossary.md) · [Troubleshooting](Troubleshooting.md)

UMF lets a game publish selected operations and load compatible Mods. **The game team integrates the framework. The author installs the game's SDK.** Choose the route that matches what you have.

## Start here

| I have… | First step | Continue with |
| --- | --- | --- |
| A game I want to play | [Check whether it supports UMF](FAQ.md) | Use the publisher's installation policy. [Discovery and approval](Troubleshooting.md#loading) |
| A UE game project | [Expose a scoreboard](GettingStarted/GameDeveloper.md) | [Game developer guide](GameDeveloperGuide.md) |
| An author SDK | [Make ScoreEcho](GettingStarted/ModAuthor.md) | [Mod author guide shipped in the SDK](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) |
| An API or setting to look up | [API overview](API/README.md) · [Generated reference](https://docs.nelaric.com/UnrealModFramework/API/) | [Configuration and metadata](Reference/Configuration.md) · [Files and tools](Reference/Tools.md) |
| A framework change | [Contributing](../CONTRIBUTING.md) | [Development and TestSuite](Development.md) · [Coding standards](CodingStandards/README.md) |

The two tutorials share one illustrative operation. Complete both with two projects, or start on the author side if the publisher already supplies the corresponding SDK and a game that triggers the Hook.

## Find a task

- **Choose a version** — [Targets and limitations](Compatibility.md) · [Upgrade old integrations or native Mods](Migration.md)
- **Design gameplay** — [APIs, Hooks and Events](GameDeveloperGuide.md#expose-capabilities-and-connect-gameplay) · [World ownership](Design.md#prepare-a-world-and-manage-its-lifetime) · [Saves and multiplayer](GameDeveloperGuide.md#persistence-and-multiplayer)
- **Create content** — [Blueprint behavior](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#create-a-mod-behavior-blueprint) · [WASM C++](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#wasm) · [Assets and mount roots](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#assets-and-identity) · [Dependencies and services](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#declare-and-bind-extensions)
- **Release a game** — [Approve archives and grant access](Security.md) · [Configure distribution](GameDeveloperGuide.md#optional-distribution-extension) · [Publish a staged game](Reference/Tools.md#publish-a-staged-game)
- **Understand the implementation** — [Architecture and execution](Design.md) · [ModTool source](../UnrealPlugins/ModFramework/Tools/Source/README.md) · [Wasmtime packages](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.md) · [Commenting standard](Development/SourceComments.md)

## Match the documentation to your build

These pages follow the checked-out revision. Find the installed version under [Releases](https://github.com/Nelaric/UnrealModFramework/releases), switch to its Git tag and open `Docs/README.md` there. For game-specific declarations and installation policy use the publisher's SDK and release notes.
