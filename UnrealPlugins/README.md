<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Unreal Engine plugins

Start with `ModFramework` in the game project. It can load local `.mod` files on its own. Each extension depends on the core plugin. Enable any combination the game needs.

| Plugin | What it adds to the game | When to use it |
| --- | --- | --- |
| [ModFramework](ModFramework/) | Exposes game APIs, hooks and events, generates the author SDK, and packages and loads Mods. Supports WebAssembly, Blueprint behaviors and cooked assets. | Start here for [game integration](../Docs/GettingStarted/GameDeveloper.md). |
| [ModExtensions_Convenience](ModExtensions_Convenience/README.md) | Binds assets in C++ and Blueprints. Also supports scene anchors, data, services, object access, saves and multiplayer checks. | Resolve a character mesh in one call or attach content to a vehicle spawned during play. |
| [ModExtensions_Distribution](ModExtensions_Distribution/README.md) | Imports local files, searches online catalogs, manages installations, versions and profiles, and provides publishing tools in the Editor. | Let players manage Mods in the game or connect to a distribution service. |
| [ModExtensions_Lua](ModExtensions_Lua/README.md) | Runs Lua source scripts in a sandbox and adds Lua declarations to the author SDK. | Let authors write gameplay scripts in Lua using the APIs the game exposes. |

Install the selected plugins side by side under `<game>/Plugins/` and enable them in the game project. For release packages and source builds, see the [game developer guide](../Docs/GameDeveloperGuide.md#install-modframework).

**Mod authors** start with the [game's SDK](../Docs/GettingStarted/ModAuthor.md). **Players** can follow the [Mod installation guide](../Docs/GettingStarted/Player.md).
