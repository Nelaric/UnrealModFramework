<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md) <img src="Docs/Assets/Logo.png" alt="UnrealModFramework Logo" align="right" width="26%">

# UnrealModFramework

[![Version](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.github.com%2Frepos%2FNelaric%2FUnrealModFramework%2Fproperties%2Fvalues&query=%24%5B0%5D.value&label=version&color=blue)](https://github.com/Nelaric/UnrealModFramework/custom-properties)
[![UE 5.6.1+](https://img.shields.io/badge/UE-5.6.1%2B-313131?logo=unrealengine&logoColor=white)](#requirements-and-status)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.md)
[![Release](https://img.shields.io/github/v/release/Nelaric/UnrealModFramework?include_prereleases&display_name=tag)](https://github.com/Nelaric/UnrealModFramework/releases)

UnrealModFramework (UMF) is a set of Unreal Engine plugins and build tools for games that opt into modding. The game team chooses the extension points. Authors work in a separate UE project with a game-specific SDK. Players install a compatible `.mod` file.

[Game quick start](Docs/GettingStarted/GameDeveloper.md) · [First Mod](Docs/GettingStarted/ModAuthor.md) · [Documentation](Docs/README.md) · [FAQ](Docs/FAQ.md)

## Who can use it?

- **Game teams** integrate `ModFramework` into a UE C++ project. One set of C++ and Blueprint declarations drives host bindings and SDK generation. The game controls discovery, permissions and when extensions can affect play.
- **Mod authors** need the game's SDK and matching Editor. Use published behavior parents in Blueprints, write C++20 compiled to WebAssembly (WASM), contribute cooked content, or combine them. Private game source is unnecessary.
- **Players** follow the game's installation policy. A game must integrate UMF first. Copying this repository into an arbitrary released UE game cannot add support.

### What the framework connects

- Call typed game APIs, extend an operation with a synchronous Hook or subscribe to an Event.
- Register content in slots, apply World Patches at approved anchors and share services in a World.
- Package locally, select versions and validate archives. Add the sibling `ModExtensions_Distribution` plugin for accounts, downloads, imports, profiles and publishing.

## One operation, two projects

In this illustrative example a game Actor `AScoreBoard` publishes a read operation and opens only the Post stage of a score change.

~~~cpp
MOD_EXPORT_API()
int32 GetScore() const;

MOD_EXPORT_HOOK(NoPre, NoOn)
int32 ChangeScore(int32 Delta);
~~~

A WASM Mod derives directly from `UScoreBoardModBehavior` in the generated SDK. When gameplay calls `ChangeScore`, this override reads the updated score from the same Actor.

~~~cpp
void Hook_PostChangeScore() override
{
    UE_LOG(LogTemp, Log, TEXT("ScoreEcho score=%d"), GetScore());
}
~~~

## Quick start

1. **Game** — [Install the plugin and expose the scoreboard](Docs/GettingStarted/GameDeveloper.md). Build the Editor target and choose **Mod → 生成 Mod SDK** in the Level Editor.
2. **Author** — [Create ScoreEcho](Docs/GettingStarted/ModAuthor.md) in an empty project. Install the supplied SDK and choose **打包Mod**. A C++ Mod needs the SDK's WASM headers and compiler. Blueprints need matching behavior types in the SDK and game, plus a target cook.
3. **In game** — Install the file from `Saved/PackagedMods/`, start a fresh game session and trigger the score change. [Troubleshooting](Docs/Troubleshooting.md)

## Requirements and status

UMF is in beta. UE 5.6.1 is the development baseline. Later UE builds are targets that need separate qualification. Match the SDK to the game release and exact Editor build. Use [Releases](https://github.com/Nelaric/UnrealModFramework/releases) and the corresponding Git tag for a published version. Branch docs describe that checkout.

Game targets include Windows and Linux x64, macOS x64 and ARM64, Android ARM64 and iOS/iPadOS ARM64 devices. Pure WASM packages can span compatible targets. Including UE assets ties the whole package to a single target and backend. [Compatibility and limitations](Docs/Compatibility.md) · [Migration](Docs/Migration.md)

## Documentation

| I want to… | Start here |
| --- | --- |
| Evaluate UMF | [Concepts](Docs/Glossary.md) · [Framework design](Docs/Design.md) |
| Integrate and release a game | [Game developer guide](Docs/GameDeveloperGuide.md) · [Configuration](Docs/Reference/Configuration.md) |
| Build or distribute a Mod | [Mod author guide shipped with the SDK](UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) |
| Look up an interface | [API reference](Docs/API/README.md) · [Files and tools](Docs/Reference/Tools.md) |
| Work on UMF | [Framework development](Docs/Development.md) · [Contributing](CONTRIBUTING.md) |

## Security

The host interprets WASM through Wasmtime/Pulley with restricted imports. Blueprint execution and cooked asset loading run in UE, outside that sandbox. Review the source of each package, approve exact cooked archives and limit exported operations. [Trust and permissions](Docs/Security.md)

## Community and license

Search [Issues](https://github.com/Nelaric/UnrealModFramework/issues) for known problems or [file a report](https://github.com/Nelaric/UnrealModFramework/issues/new/choose). See the [contribution guide](CONTRIBUTING.md) for changes and review.

Project-authored material uses the MIT License unless stated otherwise. Unreal Engine and third-party material retain their own terms. [License](LICENSE) · [Copyright and third-party notices](NOTICE.md)
