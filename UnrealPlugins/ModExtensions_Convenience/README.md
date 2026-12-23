<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# ModExtensions_Convenience

Use `ModExtensions_Convenience` to select an asset or bind an object as soon as the game creates it. The plugin is optional and runs entirely in the game. It adds no source scan or author SDK APIs.

[Game setup](../../Docs/GameDeveloperGuide.md#runtime-bindings) · [Author assets](#author-asset-convention) · [Patches](#patches-and-data) · [Services](#services-and-objects) · [Saves](#saves) · [Networking](#networking)

Enable `ModExtensions_Convenience` alongside `ModFramework`. For calls in a game `.cpp`, add `PrivateDependencyModuleNames.Add("ModConvenience");` to the module's `.Build.cs` and include `ModConvenience.h`. The examples use game-defined fields and classes.

Call on the game thread with a live World context. Register a binding before or after the World becomes ready. A one-shot lookup sees the current selection. A member binding waits for readiness, applies the selection and reverses its own changes on removal or World shutdown. PIE Worlds are independent.

## Content slots

Choose one of these calls for each use. `DefaultMesh` holds the original asset. Initialize `BodyMesh` to that asset before binding it.

| Goal | Game C++ |
| --- | --- |
| Query once with a public key | `BodyMesh = Mod::ContentSlot(this, TEXT("Body/Hero"), DefaultMesh);` |
| Derive the key from the default asset's package | `BodyMesh = Mod::ContentSlot(this, DefaultMesh);` |
| Apply the current choice to a character | `GetMesh()->SetSkeletalMesh(Mod::ContentSlot(this, TEXT("Body/Hero"), DefaultMesh));` |
| Follow the choice on this instance, even before readiness | `Mod::BindContentSlot(this, &ThisClass::BodyMesh, TEXT("Body/Hero"));` |
| Stop following it | `Mod::UnbindContent(this, &ThisClass::BodyMesh);` |

Bindings support raw pointers and `TObjectPtr<T>`. Assigning a field does not invoke a component setter. Resolution keeps the original asset while pending, missing, incompatible or tied at the best profile rank. Existing core decisions, including disable, take precedence. For repeated queries use `Mod::TContentSlot<USkeletalMesh> Body(this, TEXT("Body/Hero"), DefaultMesh);` with `Get()`, `GetDefault()`, `GetCandidates()`, `GetModId()` and `IsOverridden()`.

## Author asset convention

Use the game team's public key and asset type. For `Slots` the first key segment supplies the grant, so both `Body/Hero` and `Body/Merchant` use `Content.Body`. For `Spawn`, `Attach` and `Data`, prefix the anchor or collection name with `Patch.` and replace slashes with dots. In `Data` the final filename is the entry ID. Keep the asset name identical to the file stem.

| Game call | Author asset | Required grant |
|---|---|---|
| `ContentSlot(this, TEXT("Body/Hero"), DefaultMesh)` | `Content/UMF/Slots/Body/Hero.uasset` | `Content.Body` |
| `ContentSlot(this, DefaultMesh)` for `/Game/Heroes/Quinn.Quinn` | `Content/UMF/Slots/Heroes/Quinn.uasset` | `Content.Heroes` |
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
