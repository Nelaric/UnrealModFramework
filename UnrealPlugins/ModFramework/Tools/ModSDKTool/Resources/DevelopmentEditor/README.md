<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Mod author guide

Use this guide inside the game SDK. The game publisher supplies the supported game build, Editor build, exported operations, download channel and installation policy. All names in the ScoreEcho example are illustrative. Substitute the declarations in **your** SDK.

[Setup](#install-the-game-sdk) · [First Mod](#first-mod) · [Blueprint](#create-a-mod-behavior-blueprint) · [WASM](#wasm) · [Declarations](#declare-and-bind-extensions) · [Install](#install) · [Diagnostics](#diagnostics) · [Automation](#headless-packaging)

## Install the game SDK

1. Match the game release, UE Editor **BuildId**, operating system and architecture specified by the publisher. Install the UE platform components and SDK for any content you intend to cook. Use a Mac for iOS/iPadOS.
2. Create one independent UE project per Mod. For the example, choose **Games → Blank → Blueprint**, name it `ScoreEcho`, skip Starter Content and close the Editor. Use an ASCII letter followed by up to 63 ASCII letters, digits or underscores. Avoid names used by installed plugins.
3. Copy the supplied plugin folder into `Plugins/` beside the `.uproject`. For a release with a `Plugins/` directory, copy all its plugins together. Enable them in **Edit → Plugins**. Restart and look for **打包Mod** in the Level Editor toolbar. Keep the compiler, libraries and resources with the plugin that owns `DevelopmentEditor`.

~~~text
ScoreEcho/
  ScoreEcho.uproject
  Config/DefaultGame.ini
  Plugins/
  Content/
  Source/ScoreEcho/Public/
  Extensions.json
  Saved/PackagedMods/
~~~

`Source/` is for code, `Content/` for assets and `Extensions.json` for extra declarations. Create only what you need. Packaging writes the GUID to the configuration file and creates the output directory. Keep the author SDK separate from the game's host plugin.

| What you supply | What the SDK does |
| --- | --- |
| Blueprint or other UE content | Cook for one target without the WASM compiler. |
| SDK C++ only | Compile one wasm32 program shared by the Mod's classes, without Cook. |
| Both | Include both payloads in one target-specific archive. |

## First Mod

If the game exports a scoreboard with a `ChangeScore` Post Hook and a `GetScore()` API, create `Source/ScoreEcho/Public/ScoreEchoBehavior.h` as follows. This route needs the published WASM authoring tools. For a Blueprint-only SDK use the next section.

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

Keep `Content/` empty, click **打包Mod** and install the file from `Saved/PackagedMods/` as described below. Trigger the game's score change. Look for `ScoreEcho score=` and the new value in the game log. If the game lacks that Hook, use a callback declared in `ModWasmTypes.json`. A lifecycle class below can log without a game Actor.

### Choose an extension parent

Use **Mod Instance** (`UModInstance`) for GameInstance state or a published SDK behavior class for World behavior. Each concrete Mod extension must derive directly from an approved SDK class. The SDK's own inheritance chain remains available. Multiple C++ classes and multiple Blueprints in one Mod may share the same SDK parent. Each has its own instance and registered overrides. For example, a C++ counter and a Blueprint display can both receive the same event. Existing Hook and Event ordering applies across both languages.

Do not derive an extension from another Mod extension, including a Blueprint from a Mod C++ class. Use ordinary helpers for shared implementation. Game access goes through published functions and the objects supplied by the host. Game object properties are not exported. Mod variables, declared value arguments and event payloads remain available.

## Create a Mod behavior Blueprint

The generated `GameExport` module exposes reflected behavior parents under `Source/GameExport/Public/`. The game must include their matching host definitions. In the example the game Actor `AScoreBoard` yields `ScoreBoard.h`, `UScoreBoardModBehavior` and the picker label **ScoreBoard Mod Behavior**. A published Blueprint projection named `BP_ScoreBoard` would instead yield `BP_ScoreBoard.h` and `UBP_ScoreBoardModBehavior`.

1. In **Content Browser → Blueprint Class → All Classes**, choose **ScoreBoard Mod Behavior**. Save a concrete Blueprint under project `Content/`.
2. Select **My Blueprint → Functions → Override → Hook_PostChangeScore**. Search for the inherited `GetScore` member on **Self**. On success pass the value to **Print String** in a development game. Handle **Failed** separately. Compile and save.
3. Package for the game's target. Have the publisher approve the archive digest before installation. Trigger the same gameplay action. If both examples are present they run as independent listeners.

Generated overrides automatically register the ID and signature. `ExecuteHook_PostChangeScore()` dispatches the override. These callbacks take no payload pins. A member API uses the current source during synchronous dispatch. Handle invocation failure before interpreting the business result. In an On **wrapper**, call **Next Mod Hook** exactly once during dispatch. An observer needs no continuation.

Outside a callback use an authorized alias, provider, service or returned object. A borrowed binding expires on return. A World binding can subscribe to one source using `BindEvent_*()` and the returned token with `UnbindEvent()`. Bind delegates on the Mod instance, behaviors or their owned objects. Recompile older graphs with member calls in place of source getters and static call nodes.

## WASM

Write your C++20 Mod under `Source/<Module>/` in the standalone project and include the generated SDK behavior headers. Include each `.generated.h` header last. The SDK collects the selected units and generates the registration unit and factories. The packager compiles those units together for wasm32. The host checks each callback's channel, signature, stage and grants.

The C++ author SDK includes `Native/Include/SDK/Public/GameNativeSDK.h`, `ModWasmABI.h`, `ModWasmTypes.json` and a host-matched compiler under `Resources/Toolchains/Wasm/`. The publisher can set `WASI_SDK_PATH` to a compatible extracted WASI SDK when assembling the release. Otherwise the publisher tool provisions the pinned WASI SDK 33 archive. Mod authors use the packaged Clang, wasm-ld, headers and static libraries directly.

Use the single-threaded C++20 subset with RTTI and without C++ exceptions. The module uses the SDK's explicit initialization and exports. The host does not provide a WASI system environment. Avoid filesystem, network, thread and native UE library dependencies. If linking reports an unsupported import or an undefined symbol, remove the dependency or use a published game function.

Save this lifecycle class as `Source/ScoreEcho/Public/Instances/ScoreEcho.h`. The persistent instance runs `OnModLoadCompleted()` once after activation. Use it for Mod state and logging. `OnModWorldReady()` and `OnModWorldClosing()` receive the binding for the individual World. Actor-dependent work can run in an appropriate gameplay Hook. `OnModBeforeUnload()` runs after the Worlds have drained.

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

The SDK scans files under `Source/<module>/` that include SDK headers and their connected sources. Avoid direct includes under `Engine/`, `GameFramework/`, `UObject/` and `Modules/` in guest files. The scanner skips them. The supplied `CoreMinimal.h` shim exposes SDK types. A matching filename and final `.generated.h` include are essential for reflection. Keep the class at global scope with a single public parent.

`GameNativeSDK.h` provides the WASM implementation of the behavior interface. For the example it aliases `UScoreBoardModBehavior` to the SDK representation of `AScoreBoard`. A call returns the declared value or `void`. A rejected host call or invalid response can trap the callback. Call only functions authorized for this receiver. SDK strings are UTF-8. The text writer rejects embedded NUL and strings over 4096 bytes.

Use only published stages. `Hook_PreChangeScore` and `Hook_OnChangeScore` exist only if enabled. An On override defaults to Wrap and must call `Next()` once. For explicit operations, priority and order, supply `static constexpr Mod::Native::FExtensionOptions ConfigureExtension(FStringView Id, uint32 Stage)`. The host checks each request. For an exported `ScoreChanged` Event, override `Event_ScoreChanged()` or use `Bind_Event_ScoreChanged<&UReceiver::Method>(Receiver)` with a World-owned Mod object and retain the movable subscription handle.

### Mod data and game objects

Save this Mod-owned data class as `Source/ScoreEcho/Public/Data/PlayerData.h`. Create it in a WASM callback with `Mod::Native::NewObject<UPlayerData>()`. Use `GetClass().FindProperty()` or `FindFunction()` to access your own declared members. C++ operations on the fields and reflection use the same storage.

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

`UCLASS()` describes a globally scoped class with one public base. `UCLASS(Abstract)` can mark an abstract helper. The direct SDK parent rule still applies to every registered extension. The frontend accepts annotated instance fields and unambiguous instance methods. Supported field values include booleans, fixed-width integers, floats, UTF-8 `FString`, and strong and weak pointers to Mod objects. Reflected functions accept supported values or const references and return values or `void`. Macros and generated members belong to the standalone SDK type system.

Include `ModArchive.h` for `Mod::Native::Serialize` and `Mod::Native::Deserialize`. Include `ModNativeSDK.h` for object creation and collection. Serialization defaults to `SaveGame` fields. `EModArchive::AllPersistent` also includes other serializable fields. `Transient` fields retain their current state when restoring. Archives store declared scalar and string values. Runtime object identities and subscriptions stay in the World. `Mod::Native::CollectModGarbage()` can release cycles of reflected strong references in an active World.

`Mod::Native::FindGameObject<T>(Alias)` and `Mod::Native::TGameClass<T>` take aliases offered by the game. `Mod::Native::TGameClass<T>` can load an approved Blueprint class and construct an instance when the game grants creation. Game views expose their SDK descriptors. Use `IsValid()` to validate a borrowed game view and `Mod::Native::TStrongGameObject<T>` to request an approved strong lease. Call World-bound operations during a Game Thread callback.

When the SDK publishes local-player provider APIs, construct `FGamePlayer` with the alias offered for that provider and call the generated method. Calls resolve the alias in the current World and use that player's authorized scope.

## Lifecycle and grants

| When | Use |
| --- | --- |
| GameInstance opens | Initialize persistent state in `OnModLoadCompleted`. Blueprint receives a load notification. The WASM override takes no arguments. |
| Each World | Register subscriptions and offers in `OnModRegister`. Acquire services in `OnModBind`. WASM lifecycle implementations can receive `OnModWorldReady` after the plan is published. |
| Travel or shutdown | Drop World handles in `OnModWorldClosing`. Reacquire bindings after travel. Release remaining references in `OnModBeforeUnload` when the session ends. |

An exported function can still require a permission, matching player, writable view or authority. A manifest declares requirements. Only the game grants access. Ask the publisher which IDs and aliases it offers and how to handle missing optional dependencies.

## Declare and bind extensions

Store declarations for manual **Register Mod Extension** subscriptions, dependencies, services, content slots or patches in `Extensions.json` at the project root. The packager reads it automatically. Set `schemaVersion` to 3. The publisher's SDK supplies omitted signatures and rejects conflicting supplied signatures. The packager collects automatic callback declarations from the C++ and Blueprint implementations.

| Manifest entry | What to declare |
| --- | --- |
| `contracts` | The SDK Hook or Event `id`. If supplied, `signature` matches the SDK `signatureHash`. |
| `dependencies` | A required or optional `guid`. `minimum` is inclusive, `before` exclusive, and `required` defaults to true. |
| `services` | Service `id`, provider Mod GUID in `provider`, and the SDK `typeId`. The signature is its `serviceSignature`. The same version range and requirement fields apply. |
| `provides` | The offered service `id`, `typeId` and `version`. An offer can specify `permission` or a backing `patch`. |
| `content` | Game `slot`, logical `id` and `action` (`provide`, `replace` or `disable`). Set `asset` to a Mod soft object path for provide or replace. An optional `priority` participates in the slot's rules. |
| `patches` | Patch `id`, authorized `anchor` and one effect. Use `actorClass` for spawning. Use `componentClass` for an attachment or `dataId` and `dataAsset` for a cooked data registration. Use `conflictKey` and `required` for the conflict and failure policy, and `after` for ordering on the same anchor. A patch can require declared services with `requiresServices` or set `waitSeconds` above zero and at most 3600 for an optional Patch's first anchor. |
| `incompatible`, `requiredGrants` | List conflicting `guid` entries and permission `id` entries required under a game's grant policy. |

During **On Mod Register**, bind authorized Hook or Event handlers using **Register Mod Extension** and the SDK's callback type. Use the returned token to unsubscribe. An observer reads the payload. A modifier returns the matching value and a cancellation handler supplies a valid result when cancellation is granted. A projected World object is read-only and expires when the callback returns. Use the generated projection node to read it.

Provide a declared World service in **On Mod Register** with **Provide Mod Service**, or declare a compatible Patch Actor as its provider. Acquire a matching typed service with the SDK's **Acquire Service** node during **On Mod Bind**. Use the binding only in that World. Release gameplay and asset references in **On Mod Before Unload**.

For example, if the game defines a `Badges` slot accepting this asset type and another Mod offers optional functionality, adapt the following declarations. Replace the example GUID with that other Mod's persistent GUID. Use a different GUID for your own Mod. The slot uses the grant `Content.Badges`. Declaring it in `requiredGrants` requests early rejection if the game restricts this Mod and omits that permission. Each recognized array accepts at most 256 objects.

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
| SDK plugin | Supplied by the game. Its name identifies the SDK installation. |
| Author project | `ScoreEcho.uproject` supplies the display name, filename prefix and packaging request `pluginName`. |
| Source asset | `Content/UI/T_Badge.uasset` is `/Game/UI/T_Badge.T_Badge` in the author project. Save it and reference its soft object path. |
| Persistent ID | The first packaging pass creates `[Mod] Guid` in `Config/DefaultGame.ini` if absent. Keep this file in version control. Preserve one nonzero GUID across platforms and releases. |
| Runtime | Packaging migrates saved packages to a temporary content plugin. Its name is `Mod_<32 lowercase GUID digits>`. A typical path becomes `/Mod_<guid>/UI/T_Badge.T_Badge`. The migration map determines the exact suffix. |

A content-only Mod can omit `Source/`. A packaged asset needs a consumer, such as an approved slot or Patch. Mounting alone does not select a new texture, spawn an Actor or open a level. Use paths owned by this project. Subobject paths containing `:` are rejected by the manifest remapper.

## Migrate a native Mod

1. Remove native libraries, direct C ABI headers, manual function tables and `UMF_OpenGameInstanceV0`. The new packager has no DLL, SO or Dylib fallback.
2. Port registration code to SDK classes and generated callbacks. Move common logic out of multi-level extension hierarchies into helpers. Reparent affected Blueprints to a published SDK class.
3. Replace platform services with supported SDK operations, rebuild from source and cook affected assets with the matching release. Old native binaries cannot be repackaged as WASM.

## Install

1. Click **打包Mod** in the toolbar. The Editor saves the project and packages a WASM-only Mod immediately. For a project with assets, choose one available target, review the filename and version in the preview and click **打包 Mod**. The local target is selected when available. Install the required UE platform support and SDK if a target is missing. Use a Mac for iOS and iPadOS.
2. Find your file in `Saved/PackagedMods/`. WASM-only builds use `<project>-<version>.mod`. Builds with assets use `<project>-<version>-<platform>-<architecture>.mod`. Versions start at `1.0.0`. Adding another target to the latest release reuses its version. Rebuilding the same target or a portable package advances the version. Use the notification to cancel a job or open the output directory. On failure, see `Saved/ModPackaging/<task>/Editor.log` and `Result.json`.
3. Read `artifact` and `sha256` in the job's `Result.json`. Provide the original archive and its digest to the publisher for review. A version pin alone cannot approve cooked content. Even pure WASM may be subject to an allowlist.
4. Close the game. Use the game's importer or installation path. The default on Windows and Linux is `Mods/` beside the actual game executable. On macOS the packaged game uses `<UserSettingsDir>/<game project>/Mods/`. On mobile use the game's approved import flow. Start a fresh game process to try a replacement.
5. Distribute one matching archive per target, or one portable WASM-only file. Include game and SDK versions, Mod GUID and version, dependencies, required permissions, target and digest. Keep the same Mod version for equivalent platform builds. The toolbar derives the next number from existing output filenames. Preserve release records independently.

## Diagnostics

| Symptom | Where to look and what to change |
| --- | --- |
| Missing tool, parent or API | Check Editor BuildId, enabled plugins, `DevelopmentEditor` and the published `GameExport` types. Ask for a new SDK if the game lacks an export. |
| Compilation fails | Read the first compiler error in `Saved/ModPackaging/<task>/Editor.log`. Check SDK includes, the direct parent, generated header name, unsupported imports and matching compiler. |
| Cook fails | Check the selected target, UE platform SDK, saved assets, missing references and writable output. `Result.json` summarizes the job. |
| `Untrusted` or `BackendUnavailable` | The game needs the approved bytes and grants or the matching Pak/IoStore environment. Send the publisher the exact digest, target and diagnostic. |
| Loaded without effect | Check `LogModLoader` and `LogModExtensionHost` in the game's available logs. Check active profile, required Mods, World readiness, matching source, stage and authority. Exercise the actual game operation. |

The game's support instructions take precedence for installation and available logs. The online [FAQ](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/FAQ.md) and [troubleshooting guide](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Troubleshooting.md) describe the development branch. Use the framework tag matching your publisher's build.

## Headless packaging

Automation uses the same author project and release SDK. Set `packageProject` to `true` and use the project name for `pluginName` in the v0 request. Use a fresh output path. Paths are relative to the author project. Set `extensionsFile` to the path of any extension declarations. Use a whole-number timeout from 1 to 1440 minutes.

The `cookTarget` string is required. Set it to `""` for a WASM-only Mod. For assets, use one of `Win64/x64`, `Linux/x64`, `Android/arm64`, `IOS/arm64`, `Mac/x64` or `Mac/arm64`. Submit a separate request per target with matching `pluginName` and `modVersion` and a distinct `outputFile`.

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

The sample request assumes saved content. For the first Mod use `"cookTarget": ""` and an output filename without the target suffix. The commandlet writes `Result.json` beside the request. Inspect `status` (`Packaged` or `Failed`), `error` on failure, and `artifact` and `sha256` on success. Set `extensionsFile` explicitly when you need those declarations.
