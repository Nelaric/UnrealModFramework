<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# UnrealModFramework

UnrealModFramework adds explicit mod support to Unreal Engine games. Game developers decide which C++ and Blueprint capabilities to expose. Mod authors use a game-specific SDK in an independent UE project, and the game loads signed `.mod` packages for its release.

- Export typed APIs, synchronous Hooks and Events from game code and Blueprints.
- Load cooked content and apply World-scoped extensions, including logical content, World Patches and services shared between mods.
- Build an authoring SDK and submit content or approved native extensions to the game's packaging service.

## Requirements and status

The project targets UE 5.6.1 and later. Development and CI use UE 5.6.1. Use the authoring kit for your game's release and exact Editor build. The desktop release matrix covers Windows, Linux and macOS on x64 and ARM64. Consult the publisher for the verified platform, build configuration and content backend for a specific game. [Release targets and requirements](Docs/ModPackaging.md)

ModRuntime is in pre-release development. The plugin descriptor records the current version. [Plugin descriptor](ModRuntime/ModRuntime.uplugin)

## Get started

| I want to | Guide |
| --- | --- |
| Enable ModRuntime, expose extensions and build a game SDK | [Game integration](Docs/GameIntegration.md) |
| Install the game SDK, create a mod and test it in the game | [Mod author guide](ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) |
| Publish a game release and operate a mod build service | [Mod packaging](Docs/ModPackaging.md) |
| Understand component responsibilities and runtime guarantees | [Architecture](Docs/Architecture.md) · [Contracts](Docs/Contracts.md) · [API reference](Docs/API/README.md) |
| Run the framework tools or work on the repository | [Tools](Docs/Tools.md) · [Development workflow](Docs/DevelopmentWorkflow.md) |

See the [contribution guide](CONTRIBUTING.md) and [coding standards](Docs/CodingStandards.md) before submitting changes.

Project-authored material is provided under the MIT License unless stated otherwise. Unreal Engine and third-party material retain their own terms. [License](LICENSE) · [Copyright and third-party notices](NOTICE.md)
