<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# ModExtensions_Convenience

Use `ModExtensions_Convenience` to select an asset or bind an object as soon as the game creates it. The optional plugin exposes content bindings in C++ and Blueprints. It adds no source scan or author SDK APIs.

[Game setup](../../Docs/GameDeveloperGuide.md#runtime-bindings) · [Author assets](#author-asset-convention) · [Patches](#patches-and-data) · [Services](#services-and-objects) · [Saves](#saves) · [Networking](#networking)

Enable `ModExtensions_Convenience` alongside `ModFramework`. For calls in a game `.cpp`, add `PrivateDependencyModuleNames.Add("ModConvenience");` to the module's `.Build.cs` and include `ModConvenience.h`. The examples use game-defined fields and classes.

## Content slots

On the game thread, bind once before or after the World is ready. Declare `Mod::TContentSlot<USkeletalMesh> BodyMeshSlot;` on the character. Include `ModConvenience.h` and the corresponding UE type headers. A public header that exposes the slot requires a public dependency on `ModConvenience`.

~~~cpp
// BeginPlay. Use one binding per target.
BodyMeshSlot = Mod::BindContentSlot(GetMesh(), TEXT("Body/Hero"));

// EndPlay. Leave the current value in place and stop updates.
BodyMeshSlot.RemoveBind();
~~~

The binding captures the original asset. The selected asset is applied automatically unless a callback takes control. A missing, incompatible or tied selection falls back to the original. An explicit core disable selects null. A mounted package must first enter the active World selection. Session changes that require a restart still require it.

### Variables and callbacks

Bind a stable `USkeletalMesh*` or `TObjectPtr<USkeletalMesh>` field directly. A plain variable uses the current play World. Binding fails when UE cannot identify it. Call `RemoveBind()` before the variable moves, goes out of scope or any callback capture expires. Pass the component directly to invoke its native setter. Each example is a separate alternative.

~~~cpp
BodyMeshSlot = Mod::BindContentSlot(BodyMesh, TEXT("Body/Hero"));
BodyMeshSlot = Mod::BindContentSlot<USkeletalMesh>(BodyMesh, TEXT("Body/Hero"), [this] { RefreshPreview(); });
BodyMeshSlot = Mod::BindContentSlot(GetMesh(), TEXT("Body/Hero"),
    [this](auto Slot) { Preview(Slot.Get()); });
~~~

The first callback runs on a subsequent World tick, after the handle has been assigned. Updates to the effective asset, provider or revision are coalesced before delivery. `Get()` reads the selection, `GetApplied()` reads the target and `GetDefault()` reads the original. To accept the preview call `Apply()`. To restore before removing call `ApplyDefault()`, then `RemoveBind()`. The first removal invalidates all copies and cancels queued events. Rebinding the same target replaces its registration. Keep the handle, since dropping it does not unsubscribe.

Use `IsBound()`, `IsReady()`, `IsOverridden()` and `IsApplied()` to inspect state. `GetModId()` and `GetCandidates()` report provenance. For a custom UObject property, pass `Mod::Property(Object, &UInventory::GetIcon, &UInventory::SetIcon)` as the target. The getter reads a pointer and the setter takes a raw asset pointer. A setter may return void or a success flag.

### Blueprint and C++ targets

On **Begin Play** or **Construct**, add **Bind Content Slot**, connect a component or widget to **Target**, set **Slot ID** and store the returned **Slot**. **Asset Type** defaults to **Auto**. Choose an alternative such as **Animation** on the same node. The **Slot**, **On Changed** and property pins follow the selection. For a writable object member, leave **Target** disconnected and pick a **Variable** on Self, or connect the owner and select **Variable**.

Leave both events disconnected to apply automatically. Connect **On Changed** to receive the typed slot, or expand **On Changed Simple** for a no-argument event. Connect at most one event. Use **Get** to preview and **Apply** to accept. On **End Play** or **Destruct**, call **Remove Bind** on the slot. Check for a null result on failure.

C++ selects a `Mod::TContentAdapter<Target, Asset>` specialization from the receiver and optional index or name. In the table, `Id` is the content key. Add the callback last. An explicit default type also works, as in `Mod::BindContentSlot<USkeletalMesh>(GetMesh(), Id)`.

| C++ call | Receiver | Asset | Blueprint Asset Type and extra pin |
| --- | --- | --- | --- |
| `Mod::BindContentSlot(GetMesh(), Id)` | `USkeletalMeshComponent` | `USkeletalMesh` | Auto |
| `Mod::BindContentSlot(Weapon, Id)` | `UStaticMeshComponent` | `UStaticMesh` | Auto |
| `Mod::BindContentSlot<UAnimationAsset>(GetMesh(), Id)` | `USkeletalMeshComponent` | `UAnimationAsset` | Animation |
| `Mod::BindContentSlot(GetMesh(), Id, 0)` | `UMeshComponent` | `UMaterialInterface` | Material (Index) · Element Index |
| `Mod::BindContentSlot(GetMesh(), Id, TEXT("Armor"))` | `UMeshComponent` | `UMaterialInterface` | Material (Name) · Material Slot |
| `Mod::BindContentSlot(Decal, Id)` | `UDecalComponent` | `UMaterialInterface` | Auto |
| `Mod::BindContentSlot(MID, Id, TEXT("BaseColor"))` | `UMaterialInstanceDynamic` | `UTexture` | Auto · Parameter Name |
| `Mod::BindContentSlot(Audio, Id)` | `UAudioComponent` | `USoundBase` | Auto |
| `Mod::BindContentSlot(Trail, Id)` | `UNiagaraComponent` | `UNiagaraSystem` | Auto |
| `Mod::BindContentSlot(Emitter, Id)` | `UParticleSystemComponent` | `UParticleSystem` | Auto |
| `Mod::BindContentSlot(Avatar, Id)` | `UImage` | `UTexture2D` | Auto |
| `Mod::BindContentSlot<UMaterialInterface>(HealthBar, Id)` | `UImage` | `UMaterialInterface` | Material |

Animation requires a single-node player and leaves animation blueprints alone. Named material bindings resolve the slot again when a mesh changes. A dynamic material must already declare the texture parameter. Brush adapters preserve brush layout. The plugin uses UMG. The Niagara adapter and its typed pins are available when the engine includes Niagara and the target enables it. Its editor module supplies the Blueprint member picker.

## Author asset convention

Use the game team's public key and asset type. For `Slots` the first key segment supplies the grant, so both `Body/Hero` and `Body/Merchant` use `Content.Body`. For `Spawn`, `Attach` and `Data`, prefix the anchor or collection name with `Patch.` and replace slashes with dots. In `Data` the final filename is the entry ID. Keep the asset name identical to the file stem.

| Game call | Author asset | Required grant |
|---|---|---|
| `BindContentSlot(BodyMesh, TEXT("Body/Hero"))` | `Content/UMF/Slots/Body/Hero.uasset` | `Content.Body` |
| `BindContentSlot(BodyMesh, TEXT("Heroes/Quinn"))` | `Content/UMF/Slots/Heroes/Quinn.uasset` | `Content.Heroes` |
| `SpawnAnchor(Point, TEXT("Village/Merchant"))` | Actor Blueprint at `Content/UMF/Spawn/Village/Merchant.uasset` | `Patch.Village.Merchant` |
| `AttachAnchor(Point, TEXT("Weapon"))` | Scene component Blueprint at `Content/UMF/Attach/Weapon.uasset` | `Patch.Weapon` |
| `ExtendData(this, TEXT("Recipes"), Recipes)` | Data asset at `Content/UMF/Data/Recipes/Soup.uasset` | `Patch.Recipes` |

### Package a replacement mesh

1. In the author project with the game's SDK installed, save the skeletal mesh as `/Game/UMF/Slots/Body/Hero.Hero`. Use the rig the game supports.
2. Give the packager a runtime reference to that mesh. For example, in a concrete Mod Blueprint that directly inherits a published SDK parent, add a **Skeletal Mesh Object Reference** variable, set its class default to `Hero`, then compile and save the Blueprint. An existing runtime reference from another packaged asset works too.
3. In the author project's root `Extensions.json`, add the following grant. Keep any other declarations the Mod needs. The session checks this requirement against the game's grants.

~~~json
{
  "schemaVersion": 3,
  "requiredGrants": [{ "id": "Content.Body" }]
}
~~~

Package with the matching SDK. The packager follows runtime references from saved Mod implementation Blueprints, typed asset references collected from scripts and assets named in core `content` or `patches` declarations. If your script already supplies a typed reference to the mesh, you can skip the extra Blueprint variable. **The directory and `requiredGrants` alone do not include an asset in the package.** The runtime plugin searches the admitted package for the matching path and grant. If the grant is absent, it skips that candidate. If a declared grant is denied, admission can fail.


Leave dynamic entries out of the core `content` and `patches` arrays. Core admission still validates those arrays at startup. The plugin indexes selected packages in ascending LoadRank order. Binding changes are live within a World. Changing the mounted package set follows existing session rules.

## Patches and data

~~~cpp
Mod::SpawnAnchor(SpawnPoint);
Mod::AttachAnchor(GetMesh(), TEXT("Weapon"), TEXT("hand_r"));
Mod::RemoveAnchor(GetMesh(), TEXT("Weapon"));
Mod::ExtendData(this, TEXT("Recipes"), Recipes);
Mod::BindData(this, &ThisClass::Recipes, TEXT("Recipes"));
~~~

Anchor names default to component names. Instance, operation, name and socket identify an anchor. Only authority spawns Actors or attaches components. Removing the anchor, destroying its owner or unloading its level removes the effects. Data bindings accept arrays and FName-keyed maps of raw or TObjectPtr data asset references. Existing entries win. Unbinding removes only unchanged contributions.

## Services and objects

~~~cpp
Mod::ProvideService<IInventoryService>(this, Inventory);
auto Service = Mod::GetService<IInventoryService>(this);
Mod::WhenServiceAvailable<IInventoryService>(this, &ThisClass::OnInventoryReady);
Mod::RemoveService<IInventoryService>(this);
~~~

A native provider is a UObject kept alive by its owner. Obtain a handle even before publication and check it before each call. One listener per owner and type receives an interface pointer, a typed handle or no arguments.

For declared cross-Mod services use `Mod::ProvideService(OwnerMod, TEXT("Inventory"), Instance)`, `Mod::GetService<UInventory>(ConsumerMod, TEXT("Inventory"))` and `Mod::RemoveService(OwnerMod, TEXT("Inventory"))` in the game adapter. The result is a checked `TModResult<FModRuntimeObject<UInventory>>`. Mark late dependencies optional at package admission. Include required service and method permissions in the consumer's `requiredGrants`. Acquire a fresh view after withdrawal.

~~~cpp
Mod::ExposeObject(this, TEXT("MainShop"), Shop);
auto* Found = Mod::FindObject<UShop>(this, TEXT("MainShop"));
auto Lease = Mod::Retain(Found);
Mod::HideObject(this, Shop);
Mod::ExposeFactory<UItem>(this);
auto* Item = Mod::NewObject<UItem>(this);
Mod::ExposePlayer(LocalPlayer);
~~~

Aliases, factories and player lookups belong to the game World. Exposing a type with visible generated binding traits also registers a World API provider. These helpers leave published SDK and NativeObjects/NativePlayers policy untouched. Release any explicit strong references when done.

## Saves

~~~cpp
Coins = Mod::Load(this, TEXT("Coins"), 0);
Mod::Save(this, TEXT("Coins"), Coins);
Mod::BindSaveData(this, &ThisClass::Coins, TEXT("Coins"));
MOD_SAVE_DATA(Coins);
bool bSaved = Mod::SaveGameToSlot(this, SaveGame, SlotName, UserIndex);
auto* Loaded = Mod::LoadGameFromSlot(this, SlotName, UserIndex);
~~~

Choose either the macro or the explicit binding. Values use UE archives or reflected struct serialization. The GameInstance starts on user 0's `UMF_Variables` slot. Direct saves persist immediately. A game save includes the original UE payload, release identity, required Mods and bound fields. Load existing UE saves with the same helper. Once written, read through the plugin. Incompatible types, missing required Mods or invalid values leave the fields unchanged. Capturing and comparing the World identity requires a ready plan.

## Networking

~~~cpp
Mod::EnableNetworkHandshake(this);
Mod::OnCompatibilityFailed(this, &ThisClass::OnModFailure);
auto Manifest = Mod::GetManifest(this);
auto Result = Mod::CheckCompatibility(this, RemoteManifest);
Mod::DisableNetworkHandshake(this);
~~~

Enable on both GameInstances for subsequent standard UE connections. Failure handlers accept a const FString reference. Login checks game identity, exports and ordered Mod IDs. After PostLogin an owner-only Actor compares the loaded map, gameplay plan and dynamic catalog. A mismatch or timeout disconnects the peer. When no multiplayer plan exists, the check attempts default preparation. Games with a custom policy should establish it first.

This path uses standard PendingNetGame and GameMode events. Games requiring final confirmation before Join should keep their existing connection-level FModNetworkHandshake integration.
