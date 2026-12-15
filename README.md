<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md) <img src="Docs/Assets/Logo.png" alt="UnrealModFramework Logo" align="right" width="26%">

# UnrealModFramework

[![Version](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.github.com%2Frepos%2FNelaric%2FUnrealModFramework%2Fproperties%2Fvalues&query=%24%5B0%5D.value&label=version&color=blue)](https://github.com/Nelaric/UnrealModFramework/custom-properties)
[![UE 5.6.1+](https://img.shields.io/badge/UE-5.6.1%2B-313131?logo=unrealengine&logoColor=white)](#requirements-and-status)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.md)
[![Release](https://img.shields.io/github/v/release/Nelaric/UnrealModFramework?include_prereleases&display_name=tag)](https://github.com/Nelaric/UnrealModFramework/releases)

UnrealModFramework adds explicit mod support to Unreal Engine games. Game developers choose which C++ and Blueprint capabilities to expose. Mod authors use a game-specific SDK in an independent UE project. The game loads compatible `.mod` packages for its release.

- Export typed APIs, synchronous Hooks and Events from C++ and Blueprints.
- Load cooked content and apply World-scoped extensions, including content registration, World Patches and shared services.
- Build a game SDK that compiles C++ to portable WASM and packages Mods with UE assets separately for each target.
- Create Mod behavior Blueprints from game-exported UE parents and override published Hooks and Events.
- Write standalone C++20 Mods with generated behavior classes, lifecycle overrides and reflection for Mod-owned objects.

## Requirements and status

UnrealModFramework targets UE 5.6.1 and later. Development and CI use UE 5.6.1. Use the authoring SDK for your game's release and exact Editor build. The game targets are Windows and Linux on x86_64, Android and iOS / iPadOS on ARM64, and macOS on x86_64 and ARM64. For a specific game, the publisher identifies the tested platform, configuration and content backend. ModFramework is in pre-release development.

Install **ModFramework** to develop, build and load Mods. Add **ModExtensions_Distribution** alongside it for platform accounts, downloads, imports, installation management and online publishing.

> [!WARNING]
> The code on `main` can be used for game integration and testing, but until isolated loading is ready (expected before **`v1.0.0` or `v1.0.0-rc.0`**), **we recommend against using the current non-isolated dynamic library loading in publicly released or live projects.**

## Guides

| Reader | Guide |
| --- | --- |
| Game developer or publisher | Install the plugin, connect gameplay and publish an SDK with local Mod packaging tools. [Game developer guide](Docs/GameDeveloperGuide.md) |
| Mod author | Install the game SDK, create a Mod and package and test it. [Mod author guide](UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) |
| Framework contributor or maintainer | Build the tools and TestSuite, run checks, follow coding standards and publish API documentation. [Framework development](Docs/Development.md) |
| Reader of framework behavior | Review component responsibilities and runtime, multiplayer, save and trust contracts. [Framework design](Docs/Design.md) · [API reference](Docs/API/README.md) |

For branches, submissions and review, see the [contribution guide](CONTRIBUTING.md).

Project-authored material uses the MIT License unless stated otherwise. Unreal Engine and third-party material retain their own terms. [License](LICENSE) · [Copyright and third-party notices](NOTICE.md)
