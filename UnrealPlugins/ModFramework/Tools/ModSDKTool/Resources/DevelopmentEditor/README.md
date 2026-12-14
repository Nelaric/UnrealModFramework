<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Mod author guide

## Install the game SDK

Use the UE Editor build, platform and architecture specified by the game's publisher. Copy the complete author plugin into your standalone Mod project's `Plugins/` directory. If the release contains a `Plugins/` directory, copy its contents together and enable the game SDK and development editor plugins. Keep the supplied resources with the plugin that owns `DevelopmentEditor`.

The C++ implementations in a `.mod` file share one standard WASM module. A WASM-only package runs on any supported target with compatible game and SDK versions. Including a Blueprint, map or other UE asset ties the entire package to the selected platform and architecture.

| Project contents | Packaging work |
| --- | --- |
| Blueprints or assets only | Cook UE content without invoking the WASM compiler. |
| SDK C++ only | Compile and link one WASM module. No content cook is needed. |
| SDK C++ and UE content | Compile WASM, cook for one target and publish both payloads in the same file. |

### Choose an extension parent

Use **Mod Instance** (`UModInstance`) for GameInstance state or a published SDK behavior class for World behavior. Each concrete Mod extension must derive directly from an approved SDK class. The SDK's own inheritance chain remains available. Multiple C++ classes and multiple Blueprints in one Mod may share the same SDK parent. Each has its own instance and registered overrides. For example, a C++ counter and a Blueprint display can both receive the same event. Existing Hook and Event ordering applies across both languages.

Do not derive an extension from another Mod extension, including a Blueprint from a Mod C++ class. Use ordinary helpers for shared implementation. Game access goes through published functions and the objects supplied by the host. Game object properties are not exported. Mod variables, declared value arguments and event payloads remain available.

## Create the content

Use one UE project per Mod. Save assets and maps under the project's `Content/` directory. The project name identifies the Mod. It must start with an ASCII letter and contain at most 64 ASCII letters, digits or underscores. The packager maps project content from `/Game/` to a package root named after the project.

For Blueprint lifecycle callbacks, create a concrete Blueprint derived directly from **Mod Instance** in the project content. The packager collects eligible classes automatically.

## Create a Mod behavior Blueprint

The SDK defines UE behavior classes under `Source/GameExport/Public`. For example, `BP_ThirdPersonCharacter.h` can declare `UBP_ThirdPersonCharacterModBehavior` and include the SDK parent header `ExampleCharacter.h`. Keep using UE's Blueprint compiler and Cook. The generated `ExecuteHook_PostInit()` entry dispatches the **Hook_PostInit** override.

1. In the Content Browser, create a **Blueprint Class**. Under **All Classes**, search for an exported behavior parent such as **BP_ThirdPersonCharacter Mod Behavior**. Save the new Blueprint in the project content.
2. In **My Blueprint → Functions → Override**, choose a published event such as `Hook_PostInit`. Inside the override, call the inherited **Switch Character Gender** member node on **Self**. Use the node's **Failed** execution branch to handle an invocation failure. Read business results from the outputs defined by the API. Blueprint variables belong to the Mod behavior instance for that World.

SDK-generated overrides supply the published Hook or Event ID and signature when registering the callback.

During World preparation, the host activates each concrete implementation independently. Member APIs on the active behavior use the source of that synchronous callback. Call **Next Mod Hook** exactly once in a `Hook_On*` override. The host checks that the Hook supports Wrap and applies any per-Mod grant restriction. The generated overrides carry no payload pins. To consume a declared payload or request a different supported operation, use the explicit binding below.

In a C++ override the same call uses the ordinary member syntax.

```cpp
void Hook_PostInit() override
{
	SwitchCharacterGender(true);
}
```

Outside a callback, use a game-authorized alias, a typed World provider or service, or an object returned by a published function. Check the failure branch before using a result. The binding expires with its source, Mod or World. Borrowed objects expire when the callback returns.

Bind a delegate using the behavior's `BindEvent_*()` member and remove it using `UnbindEvent()` with the returned subscription token. A bound object receives only its own events. Bind delegates on the Mod instance, its behaviors, or their owned objects. Retain a World binding to subscribe to a particular game object. Recompile graphs using the previous SDK's source getter and static call nodes with the new member nodes.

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

## Write a C++20 Mod for WASM

Write your C++20 Mod under `Source/<Module>/` in the standalone project and include the generated SDK behavior headers. Include each `.generated.h` header last. The SDK collects the selected units and generates the registration unit and factories. The packager compiles those units together for wasm32. The host checks each callback's channel, signature, stage and grants.

The C++ author SDK includes `Native/Include/SDK/Public/GameNativeSDK.h`, `ModWasmABI.h`, `ModWasmTypes.json` and a host-matched compiler under `Resources/Toolchains/Wasm/`. The publisher can set `WASI_SDK_PATH` to a compatible extracted WASI SDK when assembling the release. Otherwise the publisher tool provisions the pinned WASI SDK 33 archive. Mod authors use the packaged Clang, wasm-ld, headers and static libraries directly.

Use the single-threaded C++20 subset with RTTI and without C++ exceptions. The module uses the SDK's explicit initialization and exports. The host does not provide a WASI system environment. Avoid filesystem, network, thread and native UE library dependencies. If linking reports an unsupported import or an undefined symbol, remove the dependency or use a published game function.

Save this lifecycle class as `Source/MyMod/Public/Instances/MyMod.h`. The GameInstance instance runs `OnModLoadCompleted()` once after activation. Use it for Mod state and logging. `OnModWorldReady()` and `OnModWorldClosing()` receive the binding for the individual World. Actor-dependent work can run in an appropriate gameplay Hook. `OnModBeforeUnload()` runs after the Worlds have drained.

```cpp
#pragma once
#include "ModInstance.h"
#include "MyMod.generated.h"

UCLASS()
class UMyMod : public UModInstance
{
    GENERATED_BODY()

public:
    void OnModLoadCompleted() override { UE_LOG(LogTemp, Log, TEXT("Mod loaded")); }
    void OnModWorldReady() override { UE_LOG(LogTemp, Log, TEXT("World ready")); }
    void OnModBeforeUnload() override { UE_LOG(LogTemp, Log, TEXT("Mod closing")); }
};
```

If the game publishes `ExampleCharacter.h` and the `ExampleHook` Post stage, save the following class as `Source/MyMod/Public/Characters/ModCharacter.h`. `Counter` is local to the Mod instance. The generated `SetHealth` and `GiveItem` calls bind to the Hook's authorized source object.

```cpp
#pragma once
#include "ExampleCharacter.h"
#include "ModCharacter.generated.h"

UCLASS()
class UModCharacter : public UExampleCharacterModBehavior
{
    GENERATED_BODY()

public:
    void Hook_PostExampleHook() override
    {
        ++Counter;
        SetHealth(1000);
        GiveItem(TEXT("Diamond"), 64);
    }

private:
    UPROPERTY(Transient)
    int32 Counter = 0;
};
```

When the game publishes `BP_ThirdPersonCharacter` with `Hook_PostInit` and `SwitchCharacterGender`, save this override as `Source/TestMod/Public/Characters/UTestModCharacter.h`. The packager resolves the SDK parent and the module API macro during WASM compilation.

```cpp
#pragma once

#include "CoreMinimal.h"
#include "BP_ThirdPersonCharacter.h"
#include "UTestModCharacter.generated.h"

UCLASS()
class TESTMOD_API UTestModCharacter : public UBP_ThirdPersonCharacterModBehavior
{
    GENERATED_BODY()

public:
    void Hook_PostInit() override
    {
        SwitchCharacterGender(true);
    }
};
```

Use the generated stage methods (`Hook_PreExampleHook`, `Hook_OnExampleHook` and `Hook_PostExampleHook`) and Event methods such as `Event_OnDeath` as published by the game. Each implementation registers its own overrides, including overrides of callbacks declared higher in the SDK hierarchy. An On override wraps the operation by default and must call `Next()` once. If needed, a class can provide `static constexpr Mod::Native::FExtensionOptions ConfigureExtension(FStringView Id, uint32 Stage)` with explicit operations, priority and order. The package's declared contract and the host's grants govern those requests. `Bind_Event_OnDeath<&UReceiver::Method>(Receiver)` binds a member of a World-owned Mod object to the published Event and returns a movable subscription handle.

Save this Mod-owned data class as `Source/MyMod/Public/Data/PlayerData.h`. Create it in a WASM callback with `Mod::Native::NewObject<UPlayerData>()`. Use `GetClass().FindProperty()` or `FindFunction()` to access your own declared members. C++ operations on the fields and reflection use the same storage.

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

`Serialize` defaults to `SaveGame` fields. `EModArchive::AllPersistent` also includes other serializable fields. `Transient` fields retain their current state when restoring. Archives store declared scalar and string values. Runtime object identities and subscriptions stay in the World. `CollectModGarbage()` can release cycles of reflected strong references in an active World.

`FindGameObject<T>()` and `TGameClass<T>` take aliases offered by the game. `TGameClass<T>` can load an approved Blueprint class and construct an instance when the game grants creation. Game views expose their SDK descriptors. Use `IsValid()` to validate a borrowed game view and `TStrongGameObject<T>` to request an approved strong lease. Call World-bound operations during a Game Thread callback.

When the SDK publishes local-player provider APIs, construct `FGamePlayer` with the alias offered for that provider and call the generated method. Calls resolve the alias in the current World and use that player's authorized scope.

## Migrate a native Mod

1. Remove native libraries, direct C ABI headers, manual function tables and `UMF_OpenGameInstanceV0`. The new packager has no DLL, SO or Dylib fallback.
2. Port registration code to SDK classes and generated callbacks. Move common logic out of multi-level extension hierarchies into helpers. Reparent affected Blueprints to a published SDK class.
3. Replace platform services with supported SDK operations, rebuild from source and cook affected assets with the matching release. Old native binaries cannot be repackaged as WASM.

## Package, install and verify

The first build records a persistent GUID in the `[Mod]` section of the author project's `Config/DefaultGame.ini`. Keep this file in version control and share the GUID across builds, platforms and releases. The project name is the display name. Assets mount under `/Mod_<32 lowercase GUID digits>/`. Refer to other Mods by GUID.

1. Click **打包 Mod** in the toolbar. The Editor saves the project and packages a WASM-only Mod immediately. For a project with assets, choose one available target, review the filename and version in the preview and click **打包 Mod**. The local target is selected when available. Install the required UE platform support and SDK if a target is missing. Use a Mac for iOS and iPadOS.
2. Find your file in `Saved/PackagedMods/`. WASM-only builds use `<project>-<version>.mod`. Builds with assets use `<project>-<version>-<platform>-<architecture>.mod`. Versions start at `1.0.0`. Adding another target to the latest release reuses its version. Rebuilding the same target or a portable package advances the version. Use the notification to cancel a job or open the output directory. On failure, see `Saved/ModPackaging/<task>/Editor.log` and `Result.json`.
3. Close the game and copy the file into the publisher's installation path. For the default layout, use `Mods/` beside the actual Windows or Linux game executable, or `~/Library/Application Support/Epic/<project>/Mods/` on macOS. Start the matching game release and exercise the extension and its content. If loading fails, check the game's log for a release, dependency, grant or package identity mismatch. Test a new version in a fresh game process.

## Headless packaging

Automation uses the same author project and release SDK. Set `packageProject` to `true` and use the project name for `pluginName` in the v0 request. Use a fresh output path. Paths are relative to the author project. Set `extensionsFile` to the path of any extension declarations. Use a whole-number timeout from 1 to 1440 minutes.

The `cookTarget` string is required. Set it to `""` for a WASM-only Mod. For assets, use one of `Win64/x64`, `Linux/x64`, `Android/arm64`, `IOS/arm64`, `Mac/x64` or `Mac/arm64`. Submit a separate request per target with matching `pluginName` and `modVersion` and a distinct `outputFile`.

~~~json
{
  "format": "UMF.ModPackageBuildRequest",
  "schemaVersion": 0,
  "packageProject": true,
  "pluginName": "MyMod",
  "modVersion": "1.0.0",
  "cookTarget": "Win64/x64",
  "extensionsFile": "",
  "outputFile": "Saved/PackagedMods/MyMod-1.0.0-Win64-x64.mod",
  "timeoutMinutes": 120
}
~~~

~~~text
UnrealEditor-Cmd "<AuthorProject.uproject>" -run=ModPackage -Request="<Request.json>" -unattended -NullRHI
~~~
