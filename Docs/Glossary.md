<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Glossary.zh-CN.md)

# Glossary

[Documentation](README.md) · [Architecture](Design.md) · [API reference](API/README.md)

## Projects and interfaces

| Term | Meaning in UMF |
| --- | --- |
| UMF | UnrealModFramework. The core plugin is `ModFramework`. |
| Host | The integrated game at runtime. A build host is the desktop machine running the tools. |
| Mod SDK | Game-specific declarations, generated types and authoring tools for an Editor build. |
| Contract | Published identity, signature, scope and permitted operations shared by the game and SDK. |
| Projection | The SDK representation of a game type, value or operation. It exposes the selected interface. |
| API | A callable operation the game exposes to a Mod. |
| ABI | Application binary interface. Defines how separately built components exchange calls and data. |
| WASM | WebAssembly. The SDK compiles C++20 into a wasm32 program for the host's interpreter. |
| UBT / UHT | Unreal Build Tool schedules target builds. Unreal Header Tool processes reflected headers and hosts the export integration. |

## Gameplay

| Term | Meaning in UMF |
| --- | --- |
| Capability / grant | An operation made available by the game and the permission given to a particular Mod to use it. |
| GameInstance | UE game instance. Its Mod session holds selected packages and persistent instances across map travel. |
| World | A UE world with its own prepared plan, services, object bindings and callbacks. |
| Mod Behavior | A World-scoped implementation derived from a published parent. Its member calls can use the source of a callback. |
| Hook | A synchronous extension point within an actual operation, with enabled Pre, On or Post stages. |
| Continuation | A single-use call from a wrapping On handler to the next handler or core operation. |
| Event | A published notification delivered immediately or on a World tick. |
| Provider / binding | A live object implementing an API and a scoped authorization to use its published view. |
| Content slot / World Patch | A game-defined set of logical asset choices, or an effect applied at an authorized World anchor. |

## Packages

| Term | Meaning in UMF |
| --- | --- |
| GUID / Mod ID | Stable Mod identity, represented as 32 lowercase hexadecimal digits for selection. |
| Cook | UE conversion of assets for a specific game target. |
| Pak / IoStore | UE container backends. Pak uses `.pak` files. IoStore uses `.utoc` and `.ucas` with accompanying Pak data in this workflow. |
| Mount point | Mapping that lets UE resolve packages under a logical root such as `/Mod_<guid>/`. |
| `.mod` | UMF archive containing metadata and a WASM program, cooked containers or both. |
