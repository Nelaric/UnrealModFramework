<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Glossary.zh-CN.md)

# Glossary

[Documentation](README.md) · [Architecture](Design.md) · [API reference](API/README.md)

## Projects and interfaces

| Term | Meaning in UMF |
| --- | --- |
| UMF | UnrealModFramework, whose core plugin is `ModFramework`. |
| Host | At runtime, the game running UMF. In a build context, the desktop machine running the tools. |
| Mod SDK | The game-specific declarations, generated types, and authoring tools built for a specific Editor build. |
| Contract | The published identity, signature, scope, and allowed operations shared between the game and its SDK. |
| Projection | The SDK-side view of a game type, value, or operation, exposing only the selected interface. |
| API | A callable operation the game exposes to Mods. |
| ABI | Application binary interface—how separately built components pass calls and data across their boundary. |
| WASM | WebAssembly. The SDK compiles C++20 into a wasm32 module executed by the host's interpreter. |
| Lua | Optional scripting language. `ModExtensions_Lua` runs the Lua source bundled in a Mod. |
| UBT / UHT | Unreal Build Tool schedules target builds; Unreal Header Tool parses reflected headers and runs the export integration. |

## Gameplay

| Term | Meaning in UMF |
| --- | --- |
| Capability / grant | A capability is an operation the game exposes; a grant is the permission given to a specific Mod to call it. |
| GameInstance | UE's game instance. Its Mod session keeps selected packages and persistent instances alive across map travel. |
| World | A UE world with its own prepared plan, services, object bindings, and callbacks. |
| Mod Behavior | A World-scoped class subclassing a published parent. Member calls on it can act on the object that triggered a callback. |
| Hook | A synchronous extension point inside a game operation, with optional Pre, On, and Post stages. |
| Continuation | A single-use handle passed to an On wrapper so it can invoke the next handler or the original operation. |
| Event | A game-published notification delivered either immediately or on a World tick. |
| Provider / binding | A provider is a live object implementing an API; a binding is a scoped handle granting access to its published view. |
| Content slot / World Patch | A content slot is a game-defined list of swappable logical assets; a World Patch applies an effect at an authorized World anchor. |
| [ModExtensions_Convenience](../UnrealPlugins/ModExtensions_Convenience/README.md) | An optional game plugin. Its `ModConvenience` module can resolve an asset once or bind a field to an active World, including after startup. |

## Packages

| Term | Meaning in UMF |
| --- | --- |
| GUID / Mod ID | A Mod's stable identifier, written as 32 lowercase hex digits when selecting packages. |
| Cook | UE's step that converts assets for a specific game target. |
| Pak / IoStore | UE asset container formats. Pak uses `.pak` files; in this workflow, IoStore pairs `.utoc` and `.ucas` with accompanying Pak data. |
| Mount point | A path mapping that lets UE resolve packages under a logical root such as `/Mod_<guid>/`. |
| `.mod` | The archive players install. It carries the Mod manifest, program files, cooked content, or a combination of these payloads. |
| `.modservice` | Service declarations shared between authors. Consumers import them from `Services/` and need the provider Mod at runtime. |
