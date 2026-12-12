<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Mod author guide

## Install the game SDK

Use the UE Editor build, platform and architecture specified by the game's publisher. Copy the provided SDK plugin into the standalone Mod project's `Plugins/` directory, then open the Mod project. The plugin is enabled by default and provides the public Blueprint and C++ interfaces.

The Windows SDK packages Windows and Linux on x64 and ARM64. The macOS SDK packages Mac x64 and ARM64 using the matching local Unreal and Apple tools. The SDK produces a single `.mod` and builds the assets and source files on your machine.

## Create the content

Use one UE project per Mod. Save assets and maps under the project's `Content/` directory. The project name identifies the Mod. It must start with an ASCII letter and contain at most 64 ASCII letters, digits or underscores. The packager maps project content from `/Game/` to a package root named after the project.

For Blueprint lifecycle callbacks, create a concrete Blueprint derived from **Mod Instance** in the project content. The packager collects eligible classes automatically.

## Create a Mod behavior Blueprint

The SDK defines each UE behavior class in its own header under `Source/GameExport/Public`. `BP_ThirdPersonCharacter.h` defines `UBP_ThirdPersonCharacterModBehavior` and includes its parent header, `ExampleCharacter.h`. A C++ UE module that subclasses the parent declares `GameExport` and `ModLoader` dependencies. For a callback such as `Hook_PostInit`, call `ExecuteHook_PostInit()`, override the Blueprint event **Hook_PostInit**, or declare `virtual void Hook_PostInit() override;` on a C++ subclass. The default `ExecuteHook_PostInit_Implementation()` invokes that virtual callback.

1. In the Content Browser, create a **Blueprint Class**. Under **All Classes**, search for an exported behavior parent such as **BP_ThirdPersonCharacter Mod Behavior**. Save the new Blueprint in the project content.
2. In **My Blueprint → Functions → Override**, choose a published event such as `Hook_PostInit`. Inside the override, call the inherited **Switch Character Gender** member node on **Self**. Use the node's **Failed** execution branch to handle an invocation failure. Read business results from the outputs defined by the API. Blueprint variables belong to the Mod behavior instance for that World.

SDK-generated overrides supply the published Hook or Event ID and signature when registering the callback.

During World preparation, the host activates only the concrete leaves of each inheritance chain within the Mod. A child Blueprint inherits the parent's overrides. Separate concrete leaf classes in the same Mod each get an instance. Member APIs on the active behavior use the source of that synchronous callback. Call **Next Mod Hook** exactly once in a `Hook_On*` override. The host checks that the Hook supports Wrap and applies any per-Mod grant restriction. The generated overrides carry no payload pins. To consume a declared payload or request a different supported operation, use the explicit binding below.

In a C++ override the same call uses the ordinary member syntax.

```cpp
void Hook_PostInit() override
{
	SwitchCharacterGender(true);
}
```

Outside a callback, find a behavior with a game-authorized alias, acquire the typed World provider or service, or use a behavior returned by an exported API. For example, `UBP_ThirdPersonCharacterModBehavior::FindBP_ThirdPersonCharacter(Mod, Alias)` returns a typed pointer or null. Retain the reference in a UE-tracked field when needed. The binding expires with its source, Mod or World. Objects returned during a callback share that callback's lease. C++ members return `TOptional<T>` for a value-returning API and `bool` to report invocation success for a void API.

Bind a delegate using the behavior's `BindEvent_*()` member and remove it using `UnbindEvent()` with the returned subscription token. A bound object receives only its own events. Bind delegates on the Mod instance, its behaviors, or their owned objects. Retain a World binding to subscribe to a particular game object. Recompile graphs using the previous SDK's source getter and static call nodes with the new member nodes.

## Declare and bind extensions

Store declarations for manual **Register Mod Extension** subscriptions, dependencies, services, content slots or patches in `Extensions.json` at the project root. The packager reads it automatically. Set `schemaVersion` to 0. The publisher's SDK supplies omitted signatures and rejects conflicting supplied signatures. The native registration entry supplies the Hook and Event signatures directly to the host.

| Manifest entry | What to declare |
| --- | --- |
| `contracts` | The SDK Hook or Event `id`. If supplied, `signature` matches the SDK `signatureHash`. |
| `dependencies` | A required or optional `modId`. `minimum` is inclusive, `before` exclusive, and `required` defaults to true. |
| `services` | Service `id`, provider Mod ID in `provider`, and the SDK `typeId`. The signature is its `serviceSignature`. The same version range and requirement fields apply. |
| `provides` | The offered service `id`, `typeId` and `version`. An offer can specify `permission` or a backing `patch`. |
| `content` | Game `slot`, logical `id` and `action` (`provide`, `replace` or `disable`). Set `asset` to a Mod soft object path for provide or replace. An optional `priority` participates in the slot's rules. |
| `patches` | Patch `id`, authorized `anchor` and one effect. Use `actorClass` for spawning. Use `componentClass` for an attachment or `dataId` and `dataAsset` for a cooked data registration. Use `conflictKey` and `required` for the conflict and failure policy, and `after` for ordering on the same anchor. A patch can require declared services with `requiresServices` or set `waitSeconds` above zero and at most 3600 for an optional Patch's first anchor. |
| `incompatible`, `requiredGrants` | List conflicting `modId` entries and permission `id` entries required under a game's grant policy. |

During **On Mod Register**, bind authorized Hook or Event handlers using **Register Mod Extension** and the SDK's callback type. Use the returned token to unsubscribe. An observer reads the payload. A modifier returns the matching value and a cancellation handler supplies a valid result when cancellation is granted. A projected World object is read-only and expires when the callback returns. Use the generated projection node to read it.

Provide a declared World service in **On Mod Register** with **Provide Mod Service**, or declare a compatible Patch Actor as its provider. Acquire a matching typed service with the SDK's **Acquire Service** node during **On Mod Bind**. Use the binding only in that World. Release gameplay and asset references in **On Mod Before Unload**.

## Write a native C++20 Mod

Write C++20 Mod behaviors under `Source/<Module>/` in the standalone Mod project and include the game's SDK behavior headers. Use the behavior base class names exposed in the UE Editor. The packager uses the same source to generate native reflection, Hook and Event declarations, and the target libraries. Include each `.generated.h` header last. The host checks the channel, signature, stage and grants when the library registers its callbacks.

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

When the game publishes `BP_ThirdPersonCharacter` with `Hook_PostInit` and `SwitchCharacterGender`, save this override as `Source/TestMod/Public/Characters/UTestModCharacter.h`. The UE Editor and the Mod packager both use this file.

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

Use the generated stage methods (`Hook_PreExampleHook`, `Hook_OnExampleHook` and `Hook_PostExampleHook`) and Event methods such as `Event_OnDeath` as published by the game. The SDK creates automatic instances for concrete leaf extension classes within the Mod and registers their actual overrides, including inherited methods. An On override wraps the operation by default and must call `Next()` once. If needed, a class can provide `static constexpr Mod::Native::FExtensionOptions ConfigureExtension(FStringView Id, uint32 Stage)` with explicit operations, priority and order. The package's declared contract and the host's grants govern those requests. `Bind_Event_OnDeath<&UReceiver::Method>(Receiver)` binds a member of a World-owned Mod object to the published Event and returns a movable subscription handle.

Save this data class as `Source/MyMod/Public/Data/PlayerData.h`. Create it in a native callback with `Mod::Native::NewObject<UPlayerData>()`. Use `GetClass().FindProperty()` or `FindFunction()` to access the declared members. C++ operations on the fields and reflection use the same storage.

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

`UCLASS()` describes a globally scoped class with one public SDK base. `UCLASS(Abstract)` marks a reusable base. The frontend accepts annotated instance fields and unambiguous instance methods. Supported field values include booleans, fixed-width integers, floats, UTF-8 `FString`, and strong and weak pointers to Mod objects. Reflected functions accept supported values or const references and return values or `void`. Macros and generated members belong to the standalone SDK type system.

`Serialize` defaults to `SaveGame` fields. `EModArchive::AllPersistent` also includes other serializable fields. `Transient` fields retain their current state when restoring. Archives store declared scalar and string values. Runtime object identities and subscriptions stay in the World. `CollectModGarbage()` can release cycles of reflected strong references in an active native World.

`FindGameObject<T>()` and `TGameClass<T>` take aliases offered by the game. `TGameClass<T>` can load an approved Blueprint class and construct an instance when the game grants creation. Game views expose their SDK descriptors. Use `IsValid()` to validate a borrowed game view and `TStrongGameObject<T>` to request an approved strong lease. Call World-bound operations on the Game Thread during a native callback.

When the SDK publishes local-player provider APIs, construct `FGamePlayer` with the alias offered for that provider and call the generated method. Calls resolve the alias in the current World and use that player's authorized scope.

## Use the v0 C ABI directly

For direct C ABI authoring, put C17 or C++20 sources and headers in `Native/` beside `Content/`. Supply the published ID and signature in each registration. The SDK builds each library locally using the published C ABI.

Include `ModExtensionABI.h` and `<ProjectName>.modextensionsabi.h`. Export `UMF_OpenGameInstanceV0` with the header's export and calling convention macros. Return a `UMF_GameInstanceSessionV0` with an `OpenWorld` callback. In that callback, check the `UMF_ExtensionHostV0` table's version and size before using `Register` with the published IDs and signatures. Use generated host function tables for game APIs. Keep C++ exceptions and object layouts inside their owning library. The game owns UE objects.

Registration and callbacks run on the Game Thread per World. Treat callback buffers and object and continuation handles as borrowed for that call. When wrapping a Hook, call `Next` exactly once. A wrapper or replacement returns `UMF_ExtensionWrite` with the complete result in the generated layout. When permitted, a `Pre` callback can return `UMF_ExtensionStop` with a valid cancellation result. A registered close callback runs after dispatch drains. Quiesce work started by the native extension before that callback returns.

## Package, install and verify

1. Click **打包 Mod** in the editor toolbar. The editor saves the project's content and the SDK cooks the assets and builds any native extensions locally.
2. Find the completed package at `Saved/PackagedMods/<project-name>-<version>.mod`. Versions start at `1.0.0` and advance automatically based on the packages in that directory. The package appears after all targets in the release SDK succeed. Use the packaging notification to cancel a running job or open a completed job's output directory. In case of errors, use `Saved/ModPackaging/<task>/Editor.log` and `Result.json` to report the failure to the publisher.
3. Close the game and copy the file into the publisher's installation path. For the default layout, use `Mods/` beside the actual Windows or Linux game executable, or `~/Library/Application Support/Epic/<project>/Mods/` on macOS. Start the matching game release and exercise the extension and its content. If loading fails, check the game's log for a release, dependency, grant or package identity mismatch. Test a new version in a fresh game process.

## Headless packaging

Automation uses the same author project and release SDK. Set `packageProject` to `true` and use the project name for `pluginName` in the v0 request. Use a fresh output path. Paths are relative to the author project. Set `extensionsFile` to the path of any extension declarations. Use a whole-number timeout from 1 to 1440 minutes.

~~~json
{
  "format": "UMF.ModPackageBuildRequest",
  "schemaVersion": 0,
  "packageProject": true,
  "pluginName": "MyMod",
  "modVersion": "1.0.0",
  "extensionsFile": "",
  "outputFile": "Saved/PackagedMods/MyMod-1.0.0.mod",
  "timeoutMinutes": 120
}
~~~

~~~text
UnrealEditor-Cmd "<AuthorProject.uproject>" -run=ModPackage -Request="<Request.json>" -unattended -NullRHI
~~~
