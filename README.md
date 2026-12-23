<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md) <img src="Docs/Assets/Logo.png" alt="UnrealModFramework Logo" align="right" width="26%">

# UnrealModFramework

[![Version](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.github.com%2Frepos%2FNelaric%2FUnrealModFramework%2Fproperties%2Fvalues&query=%24%5B0%5D.value&label=version&color=blue)](https://github.com/Nelaric/UnrealModFramework/custom-properties)
[![UE 5.6.1+](https://img.shields.io/badge/UE-5.6.1%2B-313131?logo=unrealengine&logoColor=white)](#requirements-and-status)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.md)
[![Release](https://img.shields.io/github/v/release/Nelaric/UnrealModFramework?include_prereleases&display_name=tag)](https://github.com/Nelaric/UnrealModFramework/releases)

UnrealModFramework (UMF) is a collection of Unreal Engine plugins and build tools for games that want built-in mod support. Game teams decide which extension points to expose, mod authors build in a separate UE project using a game-specific SDK, and players install compatible `.mod` archives.

[Game quick start](Docs/GettingStarted/GameDeveloper.md) · [First Mod](Docs/GettingStarted/ModAuthor.md) · [Install Mods](Docs/GettingStarted/Player.md) · [Documentation](Docs/README.md) · [FAQ](Docs/FAQ.md)

## Who can use it?

- **Game teams** add `ModFramework` to a UE C++ project. A single set of C++ and Blueprint declarations generates both host bindings and the author SDK, while the game keeps control over mod discovery, permissions, and when extensions take effect.
- **Mod authors** use the game's SDK and a matching Unreal Editor. Combine UE assets, Blueprint behaviors and C++20 compiled to WebAssembly (WASM). Games with [Lua support](UnrealPlugins/ModExtensions_Lua/README.md) also accept Lua scripts.
- **Players** can [install and update community Mods](Docs/GettingStarted/Player.md) in games that have integrated UMF. A compatible `.mod` file is enough for a local installation.

### What the framework connects

- Call typed game APIs, hook into operations synchronously, or subscribe to events.
- Register assets in content slots, apply World Patches at approved anchors, and share services within a World. The optional [ModExtensions_Convenience](UnrealPlugins/ModExtensions_Convenience/README.md) plugin lets game C++ bind an asset or add an anchor when its owner appears, even after World startup.
- Package mods locally, pick active versions, and verify archives. Add the sibling `ModExtensions_Distribution` plugin if you also want accounts, downloads, imports, profiles, and publishing.

## One operation, two projects

Here is a quick example: a game Actor `AScoreBoard` exposes a read operation and opens only the `Post` stage of a score change.

~~~cpp
MOD_EXPORT_API()
int32 GetScore() const;

MOD_EXPORT_HOOK(NoPre, NoOn)
int32 ChangeScore(int32 Delta);
~~~

A WASM Mod inherits straight from `UScoreBoardModBehavior` in the generated SDK. Whenever gameplay calls `ChangeScore`, this override reads the updated score from that same Actor.

~~~cpp
void Hook_PostChangeScore() override
{
    UE_LOG(LogTemp, Log, TEXT("ScoreEcho score=%d"), GetScore());
}
~~~

## Quick start

1. **Game** — [Install the plugin and expose the scoreboard](Docs/GettingStarted/GameDeveloper.md). Build the Editor target, then choose **Mod → 生成 Mod SDK** in the Level Editor.
2. **Author** — [Create ScoreEcho](Docs/GettingStarted/ModAuthor.md) in a blank project, install the supplied SDK, and choose **打包Mod**. C++ Mods rely on the SDK's WASM headers and compiler; Blueprints need matching behavior types in both the SDK and the game. The game developer chooses the asset packaging mode when generating the SDK.
3. **In game** — Install the file from `Saved/PackagedMods/`, start a fresh game session, and trigger the score change. If something goes wrong, check [Troubleshooting](Docs/Troubleshooting.md).

## Requirements and status

UMF is in beta, with UE 5.6.1 as the development baseline. Newer UE builds are planned targets that still need separate qualification. Match the SDK to both the game release and the exact Editor build. For a published version, grab the matching Git tag from [Releases](https://github.com/Nelaric/UnrealModFramework/releases); docs on a branch describe that checkout.

Supported game targets include Windows and Linux x64, macOS x64 and ARM64, Android ARM64, and iOS/iPadOS ARM64 devices. Program-only packages work across targets with the required executors. Assets use a fixed cook by default. The game developer can enable experimental portable content for Windows and Linux x64 and for macOS, iOS and Android ARM64. See [Compatibility and limitations](Docs/Compatibility.md) and [Migration](Docs/Migration.md).

## Documentation

| I want to… | Start here |
| --- | --- |
| Evaluate UMF | [Concepts](Docs/Glossary.md) · [Framework design](Docs/Design.md) |
| Integrate and release a game | [Game developer guide](Docs/GameDeveloperGuide.md) · [Configuration](Docs/Reference/Configuration.md) |
| Build or distribute a Mod | [Mod author guide shipped with the SDK](UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) |
| Look up an interface | [API reference](Docs/API/README.md) · [Files and tools](Docs/Reference/Tools.md) |
| Work on UMF | [Framework development](Docs/Development.md) · [Contributing](CONTRIBUTING.md) |

## Security

UMF loads compatible community Mods by default, including Blueprints and cooked assets. Wasmtime/Pulley restricts WASM imports, but UE loads assets and runs Blueprints outside that sandbox. Install Mods from sources you trust. Games that require approval must enforce it before loading. See [Trust and permissions](Docs/Security.md).

## Community and license

Check [Issues](https://github.com/Nelaric/UnrealModFramework/issues) for known problems or [file a report](https://github.com/Nelaric/UnrealModFramework/issues/new/choose). See the [contribution guide](CONTRIBUTING.md) for patch submission and review guidelines.

Code and docs written for this project are under the MIT License unless noted otherwise. Unreal Engine and third-party components keep their own terms. [License](LICENSE) · [Copyright and third-party notices](NOTICE.md)
