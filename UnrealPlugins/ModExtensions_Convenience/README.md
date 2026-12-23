<!-- Copyright (c) 2026 Nelaric Contributors -->

# ModExtensions_Convenience

[简体中文](README.zh-CN.md)

Enable the plugin in the game, depend on `ModConvenience` and include `ModConvenience.h` in the game module. The examples assume game-defined classes and fields. These runtime C++ helpers use the existing package and authorization contracts. They do not change the generated author SDK.

Call on the game thread with a live World context. Register a binding before or after the World becomes ready. A one-shot lookup sees the current selection. A member binding waits for readiness, applies the selection and reverses its own changes on removal or World shutdown. PIE Worlds are independent.

## Content slots

~~~cpp
Mesh = Mod::ContentSlot(this, TEXT("Body/Hero"), DefaultMesh);
Mesh = Mod::ContentSlot(this, DefaultMesh);
GetMesh()->SetSkeletalMesh(Mod::ContentSlot(this, TEXT("Body/Hero"), DefaultMesh));
Mod::BindContentSlot(this, &ThisClass::Mesh, TEXT("Body/Hero"));
Mod::UnbindContent(this, &ThisClass::Mesh);
~~~

Bindings support raw pointers and `TObjectPtr<T>`. Assigning a field does not invoke a component setter. Resolution keeps the original asset while pending, missing, incompatible or tied at the best profile rank. Existing core decisions, including disable, take precedence. For repeated queries use `Mod::TContentSlot<USkeletalMesh> Body(this, TEXT("Body/Hero"), DefaultMesh);` with `Get()`, `GetDefault()`, `GetCandidates()`, `GetModId()` and `IsOverridden()`.

## Author asset convention

Include the cooked asset in the package under the path shown. Use the file stem for its object name. Each row is independent.

| Game call | Author asset | Required grant |
|---|---|---|
| `ContentSlot(this, TEXT("Body/Hero"), DefaultMesh)` | `Content/UMF/Slots/Body/Hero.uasset` | `Content.Body` |
| `ContentSlot(this, DefaultMesh)` for `/Game/Heroes/Quinn.Quinn` | `Content/UMF/Slots/Heroes/Quinn.uasset` | `Content.Heroes` |
| `SpawnAnchor(Point, TEXT("Village/Merchant"))` | Actor Blueprint at `Content/UMF/Spawn/Village/Merchant.uasset` | `Patch.Village.Merchant` |
| `AttachAnchor(Point, TEXT("Weapon"))` | Scene component Blueprint at `Content/UMF/Attach/Weapon.uasset` | `Patch.Weapon` |
| `ExtendData(this, TEXT("Recipes"), Recipes)` | Data asset at `Content/UMF/Data/Recipes/Soup.uasset` | `Patch.Recipes` |

A body replacement uses this `Extensions.json`. The session verifies the grant against host policy. The plugin ignores paths without the corresponding required grant.

~~~json
{
  "schemaVersion": 3,
  "requiredGrants": [{ "id": "Content.Body" }]
}
~~~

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
