// Copyright (c) 2026 Nelaric Contributors
/** @file ConvenienceWorld.h
 * @brief Per-World data owned exclusively by the convenience plugin.
 */
#pragma once

#include "ModConvenienceTypes.h"
#include "ModAPIRegistry.h"

class ULevel;
class USceneComponent;
class UModExtensionSubsystem;

namespace Mod::Convenience
{
struct FSlotBinding;

struct FCandidate
{
	FString ModId;
	FName Package;
	FName DataId;
	int32 Rank = MAX_int32;
};

struct FMember
{
	TWeakObjectPtr<UObject> Owner;
	const void* Address = nullptr;
	FName Id;
	TFunction<FMemberAction(UObject&)> Install;
	FMemberAction Undo;
	bool bInstalled = false;
	bool bRemoved = false;

	void Apply();
	void Restore();
};

struct FAnchor
{
	TWeakObjectPtr<USceneComponent> Point;
	TWeakObjectPtr<ULevel> Level;
	FName Id;
	FName Socket;
	bool bAttach = false;
	bool bApplied = false;
	bool bRemoved = false;
	TArray<TWeakObjectPtr<UObject>> Effects;

	void Apply(struct FWorldState& State);
	void Revert();
};

struct FExposure
{
	TWeakObjectPtr<UObject> Owner;
	TWeakObjectPtr<UObject> Object;
	TSharedPtr<API::FRegistration> Registration;
};

struct FProvider
{
	TWeakObjectPtr<UObject> Owner;
	TWeakObjectPtr<UObject> Instance;
	// Adjusted to the declared C++ interface subobject. Never dereference after either weak reference expires.
	void* View = nullptr;
};

struct FSubscription
{
	TWeakObjectPtr<UObject> Owner;
	FName Type;
	TFunction<void(UObject&, void*)> Notify;
};

struct FPublishedService
{
	TWeakObjectPtr<UObject> Owner;
	TWeakObjectPtr<UObject> Instance;
	FString ModId;
	FName Type;
	FString Signature;
	TSharedPtr<API::FRegistration> Registration;
};

struct FServiceCaller;

struct FWorldState
{
	TWeakObjectPtr<UWorld> World;
	FString GameplayDigest;
	FString ContentDigest;
	TMap<FString, FString> Revisions;
	TArray<TSharedPtr<FSlotBinding>> Slots;
	TMap<FName, TArray<FCandidate>> Index;
	TMap<FName, TStrongObjectPtr<UObject>> Assets;
	TSet<FName> Loading;
	TArray<TSharedPtr<FMember>> Members;
	TArray<TSharedPtr<FAnchor>> Anchors;
	TMap<FName, FProvider> Providers;
	TMap<FName, TSharedPtr<FPublishedService>> Published;
	TMap<TWeakObjectPtr<UObject>, TSharedPtr<FServiceCaller>> Callers;
	TArray<TSharedPtr<FSubscription>> Listeners;
	TMap<FName, FExposure> Objects;
	TMap<FName, FExposure> Factories;
	bool bReady = false;
	bool bClosed = false;
	bool bUpdating = false;
	bool bCatalogDirty = false;
	bool bDispatchingSlots = false;

	void Refresh();
	void Tick();
	void Close();
	void RemoveLevel(ULevel* Level);
	void Catalog(UModExtensionSubsystem& Extensions);
	/// Resolves a snapshot after the active content selection changes.
	void ResolveSlots();
	/// Dispatches only updates queued before this pass.
	void TickSlots();
	/// Invalidates outstanding handles without writing to dying targets.
	void CloseSlots();
	void UpdateServices();
	UObject* Load(FName Package, bool bClass);
};

/** @brief Creates a state lazily, even when the core World is not yet
 * ready.
 * @param Context Live object identifying the calling World.
 * @return The World state, or empty during shutdown.
 */
TSharedPtr<FWorldState> StateFor(const UObject* Context);
/** @brief Host-side conveniences never hand native pointers to Mod
 * receivers.
 * @param Context Live object identifying the calling World.
 * @return True for a live game-owned object.
 */
bool IsHost(const UObject* Context);
FString SaveNamespace(const UObject* Context);
void StartNetworking();
void StopNetworking();
void StopSaving();
void RemoveSaveBindings(UWorld* World);
} // namespace Mod::Convenience
