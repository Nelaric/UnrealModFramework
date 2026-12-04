<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# UnrealModFramework

UnrealModFramework adds explicit mod support to Unreal Engine games. Game developers choose which C++ and Blueprint capabilities to expose. Mod authors use a game-specific SDK in an independent UE project. The game admits signed `.mod` packages for its release.

- Export typed APIs, synchronous Hooks and Events from C++ and Blueprints.
- Load cooked content and apply World-scoped extensions, including content registration, World Patches and shared services.
- Build a game SDK and submit content or approved native extensions to the game's packaging service.

## Requirements and status

UnrealModFramework targets UE 5.6.1 and later. Development and CI use UE 5.6.1. Use the author kit for your game's release and exact Editor build. The desktop release matrix covers Windows, Linux and macOS on x64 and ARM64. For a specific game, the publisher identifies the tested platform, configuration and content backend. ModRuntime is in pre-release development.

## Guides

| Reader | Guide |
| --- | --- |
| Game developer or publisher | Install the plugin, connect gameplay, build the SDK and deploy the Mod build service. [Game developer guide](Docs/GameDeveloperGuide.md) |
| Mod author | Install the game SDK, create a Mod and package and test it. [Mod author guide](ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) |
| Framework contributor or maintainer | Build the tools and TestSuite, run checks, follow coding standards and publish API documentation. [Framework development](Docs/Development.md) |
| Reader of framework behavior | Review component responsibilities and runtime, multiplayer, save and trust contracts. [Framework design](Docs/Design.md) · [API reference](Docs/API/README.md) |

For branches, submissions and review, see the [contribution guide](CONTRIBUTING.md).

Project-authored material uses the MIT License unless stated otherwise. Unreal Engine and third-party material retain their own terms. [License](LICENSE) · [Copyright and third-party notices](NOTICE.md)
