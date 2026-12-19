<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Mod author guide

This guide ships directly inside each game SDK. The game publisher provides the supported game build, Editor build, exported operations, download channel, and installation rules. The names in the `ScoreEcho` examples below are illustrative—replace them with the actual declarations from **your** SDK.

[Setup](#install-the-game-sdk) · [First Mod](#first-mod) · [Blueprint](#create-a-mod-behavior-blueprint) · [WASM](#wasm) · [Lua](#lua) · [Declarations](#declare-and-bind-extensions) · [Install](#install) · [Diagnostics](#diagnostics) · [Automation](#headless-packaging)

## Install the game SDK

1. Match the game release, UE Editor **BuildId**, OS, and architecture specified by the publisher. If you plan to cook assets, install the matching UE platform components and SDK (iOS/iPadOS requires a Mac).
2. Create a dedicated UE project for each Mod. For the example below, pick **Games → Blank → Blueprint**, name it `ScoreEcho`, leave Starter Content unchecked, and close the Editor. Project names must start with an ASCII letter followed by up to 63 ASCII letters, digits, or underscores, and must not collide with any installed plugin name.
3. Copy the SDK plugin folder into `Plugins/` next to your `.uproject` (if the release ships a `Plugins/` directory with multiple plugins, copy all of them together). Enable them under **Edit → Plugins**, restart, and verify that **打包Mod** appears on the Level Editor toolbar. Keep the bundled compiler, libraries, and resources inside the plugin that provides `DevelopmentEditor`.

~~~text
ScoreEcho/
  ScoreEcho.uproject
  Config/DefaultGame.ini
  Plugins/
  Content/
  Source/ScoreEcho/Public/
  Scripts/Lua/Main.lua
  Services/
  Extensions.json
  Saved/PackagedMods/
~~~

Use `Source/` for C++, `Scripts/Lua/` for Lua, `Services/` for imported service declarations and `Content/` for UE assets. Create only the folders you need. Add extra declarations in `Extensions.json`. Packaging writes your Mod GUID to `Config/DefaultGame.ini` and creates `Saved/PackagedMods/`. Keep the author SDK separate from the game host plugin.

| What you supply | What the SDK does |
| --- | --- |
| Blueprint or other UE content | Cooks for a single target platform. |
| SDK C++ | Compiles the C++ classes into one wasm32 module. |
| Lua with a compatible SDK | Packages UTF-8 source files with their paths relative to `Scripts/Lua/`. |
| Multiple types | Packages all implementations together. Only UE assets, including Blueprints, require a cook target. |

## First Mod

If the game exposes a scoreboard with a `ChangeScore` Post Hook and a `GetScore()` API, save the header below as `Source/ScoreEcho/Public/ScoreEchoBehavior.h` (requires WASM authoring tools in the SDK; for a Blueprint-only SDK, skip ahead to the next section):

~~~cpp
#pragma once
#include "ScoreBoard.h"
#include "ScoreEchoBehavior.generated.h"

UCLASS()
class UScoreEchoBehavior : public UScoreBoardModBehavior
{
    GENERATED_BODY()

public:
    void Hook_PostChangeScore() override
    {
        UE_LOG(LogTemp, Log, TEXT("ScoreEcho score=%d"), GetScore());
    }
};
~~~

Leave `Content/` empty, click **打包Mod**, and install the `.mod` from `Saved/PackagedMods/` as shown under [Install](#install). Trigger a score change in game and check the log for `ScoreEcho score=` with the updated value. If your game doesn't expose that Hook, pick a callback from `ModWasmTypes.json`—or use the `UModInstance` lifecycle class below to log without needing any game Actor.

### Choose an extension parent

Subclass **Mod Instance** (`UModInstance`) for GameInstance-scoped state, or a published SDK behavior class for World behavior. Every concrete Mod extension must inherit directly from an approved SDK parent (the SDK's own inheritance chain still works). A single Mod can define multiple C++ and Blueprint subclasses under the same SDK parent, each getting its own instance and callbacks—for instance, a C++ counter and a Blueprint display can listen to the same event, sharing the same cross-language Hook and Event ordering.

Never inherit one Mod extension from another (including deriving a Blueprint from a Mod C++ class); put shared logic in plain helper classes instead. All game interaction goes through published functions and host-provided objects—raw game object properties aren't exported, while your Mod's own variables, value arguments, and event payloads work normally.

## Create a Mod behavior Blueprint

The generated `GameExport` module exposes reflected behavior parents under `Source/GameExport/Public/` (the game build must include their matching host definitions). In our example, `AScoreBoard` produces `ScoreBoard.h`, `UScoreBoardModBehavior`, and the Blueprint picker label **ScoreBoard Mod Behavior**; a published Blueprint projection named `BP_ScoreBoard` produces `BP_ScoreBoard.h` and `UBP_ScoreBoardModBehavior`.

1. In **Content Browser → Blueprint Class → All Classes**, pick **ScoreBoard Mod Behavior** and save a concrete Blueprint under `Content/`.
2. Open **My Blueprint → Functions → Override → Hook_PostChangeScore**, search for the inherited `GetScore` node on **Self**, pass its output to **Print String** on success (in a development build), and handle the **Failed** branch separately. Compile and save.
3. Package for the game's target, install the `.mod`, and trigger the score change. If both the C++ and Blueprint examples are loaded, both fire independently.

Generated overrides wire up their ID and signature automatically and dispatch via `ExecuteHook_PostChangeScore()` (with no payload pins). Member APIs run against the active callback source during synchronous dispatch—always handle invocation failure before reading business results. Inside an `On` **wrapper**, call **Next Mod Hook** exactly once; plain observers don't call it.

Outside a callback, acquire objects through an authorized alias, provider, service, or API return value (borrowed bindings expire as soon as the callback returns). A World binding can listen to one source with `BindEvent_*()` and unsubscribe via `UnbindEvent()` using the returned token. Bind delegates on your Mod instance, behaviors, or objects they own. When upgrading older graphs, swap old source-getter and static-call nodes for member calls and recompile.

## WASM

Put your C++20 Mod code under `Source/<Module>/` in the standalone project, include the generated SDK behavior headers, and keep each `.generated.h` include last. The SDK gathers those units, generates registration and factory code, and compiles everything into wasm32; at runtime, the host checks every callback's channel, signature, stage, and grants.

A C++-capable SDK ships `Native/Include/SDK/Public/GameNativeSDK.h`, `ModWasmABI.h`, `ModWasmTypes.json`, and a host-matched compiler under `Resources/Toolchains/Wasm/`. When assembling the SDK, the publisher can point `WASI_SDK_PATH` at an extracted compatible WASI SDK or let the tool provision the pinned WASI SDK 33 archive. As an author, you just use the bundled Clang, wasm-ld, headers, and static libs directly.

Code runs in a single-threaded C++20 subset with RTTI enabled and C++ exceptions disabled, using the SDK's explicit initialization and exports. Because the host exposes no WASI OS environment, avoid filesystem, network, threading, and native UE library dependencies—if linking complains about an unsupported import or undefined symbol, drop the dependency or switch to a published game API.

Here is a minimal lifecycle class saved at `Source/ScoreEcho/Public/Instances/ScoreEcho.h`. The persistent instance runs `OnModLoadCompleted()` once after activation (good for Mod-wide state and logging), receives per-World bindings in `OnModWorldReady()` and `OnModWorldClosing()`, and runs `OnModBeforeUnload()` once all Worlds have drained (leave Actor-specific logic in gameplay Hooks):

```cpp
#pragma once
#include "ModInstance.h"
#include "ScoreEcho.generated.h"

UCLASS()
class UScoreEcho : public UModInstance
{
    GENERATED_BODY()

public:
    void OnModLoadCompleted() override { UE_LOG(LogTemp, Log, TEXT("Mod loaded")); }
    void OnModWorldReady() override { UE_LOG(LogTemp, Log, TEXT("World ready")); }
    void OnModBeforeUnload() override { UE_LOG(LogTemp, Log, TEXT("Mod closing")); }
};
```

The scanner collects files under `Source/<module>/` that include SDK headers along with their referenced sources, and skips any guest file that directly includes `Engine/`, `GameFramework/`, `UObject/`, or `Modules/` headers (use the bundled `CoreMinimal.h` shim for SDK types). Reflection requires a matching filename, a global-scope class with a single public base, and the `.generated.h` include last.

`GameNativeSDK.h` supplies the WASM side of the behavior interface—aliasing `UScoreBoardModBehavior` to the SDK view of `AScoreBoard` in our example. Calls return the declared value or `void`; a denied host call or invalid response can trap, so only call functions authorized for the current receiver. SDK strings are UTF-8, and the text writer rejects embedded NUL bytes and strings longer than 4096 bytes.

Only override stages the game actually enabled (`Hook_PreChangeScore` and `Hook_OnChangeScore` exist only if enabled). `On` overrides default to Wrap and must call `Next()` exactly once. To specify explicit operations, priority, or ordering, define `static constexpr Mod::Native::FExtensionOptions ConfigureExtension(FStringView Id, uint32 Stage)` (checked by the host). For an exported `ScoreChanged` Event, override `Event_ScoreChanged()` or call `Bind_Event_ScoreChanged<&UReceiver::Method>(Receiver)` on a World-owned Mod object and store the movable subscription handle.

### Mod data and game objects

Save this Mod-owned data class as `Source/ScoreEcho/Public/Data/PlayerData.h`. Instantiate it inside a WASM callback with `Mod::Native::NewObject<UPlayerData>()`, and look up your own declared members with `GetClass().FindProperty()` or `FindFunction()`—direct C++ field access and reflection share the same storage:

```cpp
#pragma once
#include "UObject.h"
#include "PlayerData.generated.h"

UCLASS()
class UPlayerData : public UObject
{
    GENERATED_BODY()

public:
    UPROPERTY(SaveGame)
    int32 Score = 0;

    UPROPERTY(Transient)
    int32 RuntimeCounter = 0;

    UPROPERTY()
    FString PlayerName;

    UFUNCTION()
    void AddScore(int32 Value) { Score += Value; }
};
```

`UCLASS()` marks a global-scope class with one public base (`UCLASS(Abstract)` marks an abstract helper, though registered extensions still must inherit directly from an approved SDK parent). Reflected instance fields support booleans, fixed-width integers, floats, UTF-8 `FString`, and strong/weak pointers to Mod objects; unambiguous reflected instance methods accept supported values or `const` references and return a supported value or `void`. All of these macros and generated members belong to the standalone SDK type system.

Include `ModArchive.h` for `Mod::Native::Serialize` and `Mod::Native::Deserialize`, and `ModNativeSDK.h` for object allocation and GC. Serialization writes `SaveGame` fields by default (use `EModArchive::AllPersistent` to include other persistent fields); `Transient` fields keep their current value on restore. Archives store declared scalars and strings only, while runtime identities and subscriptions stay in the World. Call `Mod::Native::CollectModGarbage()` to break cycles of reflected strong references in an active World.

`Mod::Native::FindGameObject<T>(Alias)` and `Mod::Native::TGameClass<T>` accept game-provided aliases—`TGameClass<T>` can load an approved Blueprint class and construct instances when the game grants creation. Game views expose their SDK descriptors: check borrowed views with `IsValid()`, request an approved strong lease with `Mod::Native::TStrongGameObject<T>`, and run World-bound operations during Game Thread callbacks.

When the SDK exposes local-player provider APIs, construct `FGamePlayer` with that provider's alias and invoke the generated method—calls resolve the alias in the current World under that player's authorized scope.

## Lua

Check for `Resources/Authoring/<key>/Generated/Game.lua` in the SDK. The game must include the Lua executor. Add the generated declarations to your LuaLS workspace library for completions and keep them outside your Mod's script folder.

Save the following example as `Scripts/Lua/Main.lua` in the author project. Leave `Content/` empty, package the Mod and start the game with the resulting `.mod`. Look for `ScoreEcho loaded` when the session starts.

~~~lua
function ModInstance:OnModLoadCompleted()
    Mod.Log("ScoreEcho loaded")
end
~~~

Use UTF-8 and lowercase `.lua` extensions. The packager recognizes direct declarations such as `function ModInstance:OnModLoadCompleted()`. Define functions and load bundled modules at file scope. Access game objects inside a callback. For example, `require("Utils.Counter")` loads `Scripts/Lua/Utils/Counter.lua` from the same Mod. The archive contains readable source, so keep credentials out of scripts.

If the Mod exports services, the packager writes `<project>.modservice` next to the archive. Share this file with other authors. Consumers put it under `Services/` at the root of their project and use a literal name such as `Mod.Service("Inventory")` in a suitable callback. Players need the provider's `.mod` at runtime.

## Lifecycle and grants

| When | Use |
| --- | --- |
| GameInstance opens | Initialize persistent state in `OnModLoadCompleted` (Blueprints receive a load notification; the WASM override takes no arguments). |
| Each World | Register subscriptions and service offers in `OnModRegister`, then acquire services in `OnModBind`. Use `OnModWorldReady` for initialization that needs the published World plan. |
| Travel or shutdown | Drop World handles in `OnModWorldClosing` and reacquire bindings after travel; release remaining references in `OnModBeforeUnload` as the session ends. |

Even if a function is exported, calling it may still require a grant, matching player, writable view, or server authority. Your manifest only declares what the Mod expects—only the game grants access. Check the publisher's docs for available IDs, aliases, and how missing optional dependencies should behave.

## Declare and bind extensions

Put declarations for manual **Register Mod Extension** subscriptions, dependencies, services, content slots, or Patches in `Extensions.json` at the project root (read automatically by the packager). Set `schemaVersion` to `3`. The publisher's SDK fills in omitted signatures and rejects mismatched ones. The packager collects automatic C++, Blueprint and Lua callbacks.

| Manifest entry | What to declare |
| --- | --- |
| `contracts` | The SDK Hook or Event `id` (if you include `signature`, it must match the SDK's `signatureHash`). |
| `dependencies` | A required or optional `guid`, with inclusive `minimum`, exclusive `before`, and `required` (default `true`). |
| `services` | Service `id`, provider Mod GUID (`provider`), SDK `typeId`, `serviceSignature`, plus the same version range and `required` fields. |
| `provides` | Offered service `id`, `typeId`, and `version`, optionally with `permission` or a backing `patch`. |
| `content` | Game `slot`, logical `id`, and `action` (`provide`, `replace`, or `disable`). For `provide` or `replace`, set `asset` to a Mod soft object path; optional `priority` participates in slot resolution. |
| `patches` | Patch `id`, authorized `anchor`, and one effect (`actorClass` to spawn, `componentClass` to attach, or `dataId` + `dataAsset` to register cooked data). Supports `conflictKey`, `required`, same-anchor `after` ordering, `requiresServices`, and `waitSeconds` (`> 0` and `<= 3600`) for waiting on an optional Patch's first anchor. |
| `incompatible`, `requiredGrants` | Conflicting `guid` entries and required permission `id` entries under the game's grant policy. |

In **On Mod Register**, bind authorized Hook or Event handlers via **Register Mod Extension** with the SDK callback type, keeping the returned token to unsubscribe later. Observers inspect payloads, modifiers return a matching value, and cancellation handlers return a valid result when cancellation is permitted. Projected World objects are read-only and expire when the callback returns—read them through the generated projection nodes.

Register declared World services during **On Mod Register** with **Provide Mod Service** (or back them with a compatible Patch Actor), and fetch typed bindings during **On Mod Bind** with **Acquire Service**. Keep service bindings strictly within that World, and release gameplay and asset references in **On Mod Before Unload**.

Here is an example for a game with a `Badges` texture slot and an optional dependency on another Mod (swap in the other Mod's real persistent GUID—never your own). Listing `Content.Badges` under `requiredGrants` makes the host reject early if this Mod is restricted and lacks that permission. Each supported array holds up to 256 entries:

~~~json
{
  "schemaVersion": 3,
  "requiredGrants": [{ "id": "Content.Badges" }],
  "dependencies": [
    { "guid": "0123456789abcdef0123456789abcdef", "minimum": "1.0.0", "before": "2.0.0", "required": false }
  ],
  "content": [
    { "slot": "Badges", "id": "HighScore", "action": "provide", "asset": "/Game/UI/T_Badge.T_Badge" }
  ]
}
~~~

## Assets and identity

| Name | Example and meaning |
| --- | --- |
| SDK plugin | Supplied by the game; its name identifies the SDK install. |
| Author project | `ScoreEcho.uproject` supplies the display name, archive prefix, and packaging request `pluginName`. |
| Source asset | `Content/UI/T_Badge.uasset` resolves to `/Game/UI/T_Badge.T_Badge` in your project—save it and reference its soft object path. |
| Persistent ID | First packaging creates `[Mod] Guid` in `Config/DefaultGame.ini` if missing. Commit this file and keep the same nonzero GUID across platforms and releases. |
| Runtime | Packaging migrates saved assets into a temporary content plugin named `Mod_<32 lowercase GUID digits>`, turning paths into `/Mod_<guid>/UI/T_Badge.T_Badge` (exact suffix per migration map). |

Content-only Mods don't need a `Source/` folder. Packaged assets still need a consumer such as a content slot or World Patch—mounting alone won't swap a texture, spawn an Actor, or open a map. Stick to paths owned by your project; the manifest remapper rejects subobject paths containing `:`.

## Migrate a native Mod

1. Strip out native libraries, direct C ABI headers, hand-written function tables, and `UMF_OpenGameInstanceV0`—packaging has no DLL, SO, or Dylib fallback.
2. Port registration code to SDK classes and generated callbacks, pull shared logic out of deep extension hierarchies into plain helpers, and reparent Blueprints directly to published SDK classes.
3. Replace platform calls with supported SDK operations, rebuild from source, and recook assets against the matching release—old native binaries cannot be repacked as WASM.

## Install

1. Choose **打包Mod** on the toolbar. The Editor saves the project. A program-only Mod packages immediately. If you have UE assets, choose a target, check the filename and version, and click **打包 Mod**. Install platform support and the platform SDK for any missing target. iOS and iPadOS require a Mac.
2. Open `Saved/PackagedMods/`. Program-only packages use `<project>-<version>.mod`. Cooked packages use `<project>-<version>-<platform>-<architecture>.mod`. The first version is `1.0.0`. Adding a target to the latest release reuses that version. Rebuilding the same target or a program-only Mod bumps it. For failures, check `Saved/ModPackaging/<task>/Editor.log` and `Result.json`.
3. Find the `.mod` at the `artifact` path in `Result.json`. Share the file via a channel the game supports. `sha256` identifies the exact archive. UMF requires no per-release approval, including for cooked content.
4. Close the game and install through the game's importer or Mods directory (by default: `Mods/` next to the game binary on Windows/Linux, `<UserSettingsDir>/<game project>/Mods/` on packaged macOS, or the game's import flow on mobile). Restart the game process when testing a replacement build.
5. Publish one archive per target (or one archive for all compatible targets if the Mod has no UE assets), listing the game and SDK versions, Mod GUID and version, dependencies, required permissions, target, and SHA-256. Keep equivalent platform builds on the same Mod version—because the toolbar infers the next version from existing filenames in `Saved/PackagedMods/`, track your release history separately.

## Diagnostics

| Symptom | Where to look and what to change |
| --- | --- |
| Missing tool, parent, or API | Verify Editor BuildId, enabled plugins, `DevelopmentEditor`, and published `GameExport` types. Ask the game team for an updated SDK if an export is missing. |
| Lua scripts missing | Check for a Lua-enabled SDK, UTF-8 `.lua` files in `Scripts/Lua/` and at least one SDK callback or service provider. A collection of helper functions alone does not define an implementation. |
| Compilation fails | Check the first compiler error in `Saved/ModPackaging/<task>/Editor.log`, verifying SDK includes, direct parent class, generated header name, disallowed imports, and compiler version. |
| Cook fails | Check the chosen target, UE platform SDK, saved assets, broken references, and write permissions; `Result.json` summarizes the job. |
| `Untrusted` | The game has not granted a required capability. Check the error detail for the permission name. |
| `BackendUnavailable` | Check that the game supports the selected Pak or IoStore backend on your target. |
| Loaded without effect | Check `LogModLoader` and `LogModExtensionHost` in the game's logs, verify the active profile, required Mods, World readiness, source object, Hook stage, and authority, and make sure the gameplay action actually runs. |

Always defer to the game's own support docs for install steps and log locations. The online [FAQ](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/FAQ.md) and [Troubleshooting guide](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Troubleshooting.md) track `main`, so switch to the Git tag matching your publisher's build.

## Headless packaging

CI and automation use the same author project and release SDK. In the v0 JSON request, set `packageProject` to `true`, set `pluginName` to the project name, choose an unused `outputFile` (paths are relative to the author project), optionally point `extensionsFile` at your manifest, and set an integer `timeoutMinutes` between 1 and 1440.

Set `cookTarget` to `""` for a program-only Mod. Choose one of `Win64/x64`, `Linux/x64`, `Android/arm64`, `IOS/arm64`, `Mac/x64`, or `Mac/arm64` when assets are present. Run one request per target, reusing `pluginName` and `modVersion` with a unique `outputFile` for each.

~~~json
{
  "format": "UMF.ModPackageBuildRequest",
  "schemaVersion": 0,
  "packageProject": true,
  "pluginName": "ScoreEcho",
  "modVersion": "1.0.0",
  "cookTarget": "Win64/x64",
  "extensionsFile": "",
  "outputFile": "Saved/PackagedMods/ScoreEcho-1.0.0-Win64-x64.mod",
  "timeoutMinutes": 120
}
~~~

~~~text
UnrealEditor-Cmd "<path-to-ScoreEcho.uproject>" -run=ModPackage -Request="<Request.json>" -unattended -NullRHI
~~~

The sample above assumes saved assets; for the pure WASM `ScoreEcho` tutorial, set `"cookTarget": ""` and drop the platform suffix from `outputFile`. The commandlet writes `Result.json` next to the request—check `status` (`Packaged` or `Failed`), `error` on failure, and `artifact` + `sha256` on success. Set `extensionsFile` explicitly whenever you want `Extensions.json` included.
