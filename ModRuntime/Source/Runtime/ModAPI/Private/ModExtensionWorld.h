// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionWorld.h
 * @brief Holds GameInstance sessions and World dispatch state.
 * @details Part of the ModAPI module.
 */
#pragma once

#include "ModAPINative.h"
#include "ModExtensionSubsystem.h"
#include "ModLoader.h"
#include "ModInstance.h"

class AActor;
class UModAPIHostSubsystem;
namespace Mod::API
{
struct FLocalPlayerCaller;
} // namespace Mod::API
namespace Mod::Extension
{
class FNativeExtension;
class FNativeGameInstance;
struct FBlueprintBehaviorFrame;
} // namespace Mod::Extension

/// Owns admitted packages and extension instances for a GameInstance.
struct FModExtensionSession
{
	/// Holds a loaded class and its optional persistent lifecycle object.
	struct FObject
	{
		TStrongObjectPtr<UClass> Class;
		TStrongObjectPtr<UModInstance> Lifecycle;
	};

	/// Retains one admitted Mod's Unreal objects and native session.
	struct FMod
	{
		TArray<FObject> Objects;
		TSharedPtr<Mod::Extension::FNativeGameInstance> Native;
	};

	/// Releases extension instances before dropping the package lease.
	~FModExtensionSession();
	/** @brief Admits packages and starts their persistent extension instances.
	 * @param Game GameInstance that owns the session.
	 * @param Selection Package constraints used to resolve the startup order.
	 * @param Grants Capability overrides indexed by Mod ID.
	 * @param Error Receives the startup diagnostic on failure.
	 * @return True when the selected packages and their instances are ready.
	 */
	bool Start(UGameInstance& Game, const Mod::Loader::FPackageSelection& Selection,
	           const TMap<FString, TSet<FName>>& Grants, FString& Error);
	/** @brief Checks whether a World can reuse this GameInstance session.
	 * @param Selection Package constraints requested by the World.
	 * @param Grants Requested capability overrides indexed by Mod ID.
	 * @param Error Receives the reason the session cannot be reused.
	 * @return True when the existing package set and grants satisfy the request.
	 */
	bool Matches(const Mod::Loader::FPackageSelection& Selection, const TMap<FString, TSet<FName>>& Grants,
	             FString& Error) const;
	/// Tears down persistent extension instances in reverse startup order.
	void ReleaseInstances();

	/// Lease that keeps the admitted package set valid for this session.
	TSharedPtr<const Mod::Loader::FPackageSessionLease> Admission;
	/// Permission restrictions indexed by the associated Mod ID.
	TMap<FString, TOptional<TSet<FName>>> GrantRestrictions;
	/// Mounted packages retained for the duration of the session.
	TArray<TSharedPtr<const Mod::Loader::FMountedPackage>> Packages;
	/// Persistent extension instances in package startup order.
	TArray<FMod> Mods;
	FString StartupError;
	bool bReady = false;
};

/// Owns dispatch, service, content, and patch state for one World.
struct FModExtensionWorld : TSharedFromThis<FModExtensionWorld>
{
	/// Type used for content key in the generated API and extension runtime.
	using FContentKey = Mod::Extension::FContentKey;
	/// Type used for channel in the generated API and extension runtime.
	using FChannel = Mod::Extension::FChannel;
	/// Type used for world policy in the generated API and extension runtime.
	using FWorldPolicy = Mod::Extension::FWorldPolicy;

	/// Phases of a World extension session from setup through teardown.
	enum class EState : uint8
	{
		/// The World extension state has not started preparation.
		New,
		/// Definitions and packages are being prepared for dispatch.
		Preparing,
		/// The World can accept extension dispatch.
		Ready,
		/// New dispatch stops while active work winds down.
		Draining,
		/// The World extension state has completed teardown.
		Closed,
	};

	/// Provides mod support for the generated API and extension runtime.
	struct FMod
	{
		/// Shared package state used by the mod.
		TSharedPtr<const Mod::Loader::FMountedPackage> Package;
		/// Keeps the instances alive while the mod owns this record.
		TArray<TStrongObjectPtr<UObject>> Instances;
		/// Records the registered instances selected for the mod.
		int32 RegisteredInstances = 0;
		/// Shared native state used by the mod.
		TSharedPtr<Mod::Extension::FNativeExtension> Native;
		/// Keeps the native owner alive while the mod owns this record.
		TStrongObjectPtr<UModInstance> NativeOwner;
	};

	/// Snapshot of one game-owned patch anchor and its admission rules.
	struct FAnchor
	{
		/// Weak Unreal object reference for the level in the anchor.
		TWeakObjectPtr<ULevel> Level;
		/// Records the transform selected for the anchor.
		FTransform Transform;
		/// Records the permission selected for the anchor.
		FName Permission;
		/// Records the generation selected for the anchor.
		uint64 Generation = 0;
		/// Records the rules selected for the anchor.
		Mod::Extension::FPatchAnchorRules Rules;
		/// Keeps the data asset type alive while the anchor owns this record.
		TStrongObjectPtr<UClass> DataAssetType;
	};

	/// Prepared Mod patch awaiting a compatible World anchor.
	struct FPatch
	{
		/// Identifier used by the patch to match the mod.
		FString ModId;
		/// Records the definition selected for the patch.
		Mod::Loader::FWorldPatch Definition;
		/// Records the revision selected for the patch.
		FString Revision;
		/// Keeps the asset alive while the patch owns this record.
		TStrongObjectPtr<UObject> Asset;
		/// Collection of required patches tracked by the patch.
		TArray<FString> RequiredPatches;
		/// Records the anchor deadline selected for the patch.
		double AnchorDeadline = 0;
		/// Flag consulted when handling found anchor in the patch.
		bool bFoundAnchor = false;
	};

	/// Applied effect tracked against the issuing anchor generation.
	struct FAppliedPatch
	{
		/// Position of the patch in the associated input.
		int32 PatchIndex = INDEX_NONE;
		/// Records the anchor generation selected for the applied patch.
		uint64 AnchorGeneration = 0;
		/// Weak Unreal object reference for the effect in the applied patch.
		TWeakObjectPtr<UObject> Effect;
		/// Collection of depends on tracked by the applied patch.
		TArray<FString> DependsOn;
	};

	/// Owns a registered service and its provider while the entry is active.
	struct FServiceEntry
	{
		/// Weak Unreal object reference for the owner in the service entry.
		TWeakObjectPtr<UModInstance> Owner;
		/// Identifier used by the service entry to match the mod.
		FString ModId;
		/// Records the definition selected for the service entry.
		Mod::Extension::FService Definition;
		/// Records the registration selected for the service entry.
		Mod::API::FRegistration Registration;
		/// Keeps the target alive while the service entry owns this record.
		TStrongObjectPtr<UObject> Target;
		/// Position of the patch in the associated input.
		int32 PatchIndex = INDEX_NONE;
		/// Records the anchor generation selected for the service entry.
		uint64 AnchorGeneration = 0;
	};

	/** @brief Initializes a mod extension world for the generated API and
	 * extension runtime.
	 * @param InWorld In world supplied for the current operation.
	 * @param InGeneration In generation supplied for the current operation.
	 */
	explicit FModExtensionWorld(UWorld& InWorld, uint64 InGeneration);
	/** @brief Prepares the error used by the mod extension world.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool Prepare(FString& Error);
	/** @brief Installs the definitions for the mod extension world.
	 * @param Definitions Definitions supplied for the current operation.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool InstallDefinitions(TArray<Mod::Extension::FDefinition> Definitions, FString& Error);
	/** @brief Looks up the definition used by the mod extension world.
	 * @param Id Identifier used to select the ID.
	 * @return Borrowed published definition, or nullptr for an unknown ID.
	 */
	const Mod::Extension::FDefinition* FindDefinition(FName Id) const;
	/** @brief Looks up the channel used by the mod extension world.
	 * @param Id Identifier used to select the ID.
	 * @return Shared dispatch channel, or empty for an unknown point.
	 */
	TSharedPtr<FChannel> FindChannel(FName Id) const;
	/** @brief Returns the restrict inherited source associated with the mod
	 * extension world.
	 * @param Definition Definition supplied for the current operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param OutSignature Destination for the signature.
	 * @param Handler Handler supplied for the current operation.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool RestrictInheritedSource(const Mod::Extension::FDefinition& Definition, FName TypeId, FString& OutSignature,
	                             Mod::Extension::FHandler& Handler) const;
	/** @brief Selects the packages for the mod extension world.
	 * @param Host Host supplied for the current operation.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool SelectPackages(UModAPIHostSubsystem& Host, FString& Error);
	/** @brief Handles fail for the mod extension world.
	 * @param Error Error supplied for the current operation.
	 * @param Detail Detail supplied for the current operation.
	 * @param bRestartRequired Whether to apply the restart required behavior.
	 */
	void Fail(Mod::API::EError Error, FString Detail, bool bRestartRequired = false);
	/** @brief Handles calculate gameplay digest for the mod extension world.
	 * @return Text result for calculate gameplay digest.
	 */
	FString CalculateGameplayDigest() const;
	/// Handles finish dispatch for the mod extension world.
	void FinishDispatch();
	/// Dispatches the queued events for the mod extension world.
	void DispatchQueuedEvents();
	/// Stops new dispatch and drains outstanding World extension work.
	void Drain();
	/** @brief Refreshes the snapshots for the mod extension world.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool RefreshSnapshots(FString& Error);
	/** @brief Validates the services for the mod extension world.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @param bAfterPatches Whether to apply the after patches behavior.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool ValidateServices(FString& Error, bool bAfterPatches = true) const;
	/** @brief Reports whether the current value is patch service.
	 * @param Need Need supplied for the current operation.
	 * @return True when the patch service condition holds.
	 */
	bool IsPatchService(const Mod::Loader::FServiceDependency& Need) const;
	/** @brief Resolves the content for the mod extension world.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool ResolveContent(FString& Error);
	/** @brief Loads the content used by the mod extension world.
	 * @param Key Key used to identify the entry within the current scope.
	 * @param Content Content supplied for the current operation.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool LoadContent(const FContentKey& Key, Mod::Extension::FResolvedContent& Content, FString& Error);
	/** @brief Prepares the patches used by the mod extension world.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool PreparePatches(FString& Error);
	/** @brief Applies the patches in the mod extension world.
	 * @param bInitial Whether to apply the initial behavior.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool ApplyPatches(bool bInitial, FString& Error);
	/** @brief Reports whether the mod extension world supports patch.
	 * @param Patch Patch supplied for the current operation.
	 * @param Anchor Anchor supplied for the current operation.
	 * @return True when the patch condition holds.
	 */
	bool SupportsPatch(const FPatch& Patch, const FAnchor& Anchor) const;
	/** @brief Returns the commit patch associated with the mod extension world.
	 * @param Index Index supplied for the current operation.
	 * @param Anchor Anchor supplied for the current operation.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool CommitPatch(int32 Index, const FAnchor& Anchor, FString& Error);
	/** @brief Describes the patch for the mod extension world.
	 * @param Index Index supplied for the current operation.
	 * @param AnchorGeneration Anchor generation supplied for the current
	 * operation.
	 * @return Patch origin result for describe patch.
	 */
	Mod::Extension::FPatchOrigin DescribePatch(int32 Index, uint64 AnchorGeneration) const;
	/** @brief Registers the patch services in the mod extension world.
	 * @param PatchIndex Patch index supplied for the current operation.
	 * @param AnchorGeneration Anchor generation supplied for the current
	 * operation.
	 * @param Actor Actor supplied for the current operation.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool RegisterPatchServices(int32 PatchIndex, uint64 AnchorGeneration, AActor& Actor, FString& Error);
	/** @brief Reports whether the current value is service available.
	 * @param Need Need supplied for the current operation.
	 * @param Consumer Mod instance requesting access to the service.
	 * @return True when the service available condition holds.
	 */
	bool IsServiceAvailable(const Mod::Loader::FServiceDependency& Need, const FString& Consumer) const;
	/** @brief Handles revert patches for the mod extension world.
	 * @param AnchorGeneration Anchor generation supplied for the current
	 * operation.
	 */
	void RevertPatches(uint64 AnchorGeneration = 0);
	/** @brief Reports whether the current value is patch applied.
	 * @param Index Index supplied for the current operation.
	 * @param AnchorGeneration Anchor generation supplied for the current
	 * operation.
	 * @return True when the patch applied condition holds.
	 */
	bool IsPatchApplied(int32 Index, uint64 AnchorGeneration) const;
	/// Removes effects tied to anchors that left the current World.
	void FlushRemovedAnchors();
	/** @brief Returns the grant restriction associated with the mod extension
	 * world.
	 * @param ModId Identifier used to select the mod.
	 * @return Permission restriction for this Mod, including an unset state.
	 */
	const TOptional<TSet<FName>>& GetGrantRestriction(const FString& ModId) const;
	/** @brief Reports whether the mod extension world has grant.
	 * @param ModId Identifier used to select the mod.
	 * @param Permission Permission supplied for the current operation.
	 * @return True when the grant condition holds.
	 */
	bool HasGrant(const FString& ModId, FName Permission) const;
	/** @brief Creates the API caller for the mod extension world.
	 * @param ModId Identifier used to select the mod.
	 * @return Result containing the caller or an API error.
	 */
	TModResult<Mod::API::FCaller> CreateAPICaller(const FString& ModId) const;
	/** @brief Binds a caller to the approved API scope of a local player.
	 * @param Player Player supplied for the current operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param ModId Identifier used to select the mod.
	 * @return Result containing the local player caller or an API error.
	 */
	TModResult<Mod::API::FLocalPlayerCaller> OpenLocalPlayer(ULocalPlayer* Player, FName TypeId, const TCHAR* Signature,
	                                                         const FString& ModId) const;
	/** @brief Handles owns for the mod extension world.
	 * @param Instance Instance supplied for the current operation.
	 * @return Whether the mod extension world accepted the requested operation.
	 */
	bool Owns(const UObject& Instance) const;
	/** @brief Looks up the object rule used by the mod extension world.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Alias Alias supplied for the current operation.
	 * @param Type Text supplied to the mod extension world.
	 * @return Matching authorized object rule, or nullptr if none applies.
	 */
	const Mod::Extension::FNativeObjectRule* FindObjectRule(const UObject& Owner, FName Alias, FName Type) const;
	/** @brief Looks up the player rule used by the mod extension world.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Alias Alias supplied for the current operation.
	 * @param Type Text supplied to the mod extension world.
	 * @return Matching authorized player rule, or nullptr if none applies.
	 */
	const Mod::Extension::FNativePlayerRule* FindPlayerRule(const UObject& Owner, FName Alias, FName Type) const;
	/** @brief Handles admit for the mod extension world.
	 * @param Definition Definition supplied for the current operation.
	 * @return Whether the mod extension world accepted the requested operation.
	 */
	bool Admit(const Mod::Extension::FDefinition& Definition) const;

	/// Weak Unreal object reference for the world in the mod extension world.
	TWeakObjectPtr<UWorld> World;
	/// Generation used to distinguish this World from stale callers.
	const uint64 Generation;
	/// Current lifecycle phase of the World extension state.
	EState Phase = EState::New;
	/// Number of active dispatch frames in this World.
	int32 Depth = 0;
	/// Records whether the mod extension world is dirty.
	bool bDirty = false;
	/// Diagnostic recorded when extension setup cannot register an entry.
	FString RegistrationError;
	/// Digest of the gameplay input.
	FString GameplayDigest;
	/// Flag consulted when handling patch committed in the mod extension world.
	bool bPatchCommitted = false;
	/// Records the failure selected for the mod extension world.
	Mod::Extension::FWorldFailure Failure;
	/// Callback used to report a World extension failure to the host.
	Mod::Extension::FOnWorldFailure FailureHandler;
	/// Records the cleanup owner selected for the mod extension world.
	TOptional<FObjectKey> CleanupOwner;
	/// Flag consulted when handling binding services in the mod extension world.
	bool bBindingServices = false;
	/** @brief Flag consulted when handling staging saved state in the mod
	 * extension world.
	 */
	bool bStagingSavedState = false;
	/// Flag consulted when handling stopping in the mod extension world.
	bool bStopping = false;
	/// Records the last anchor selected for the mod extension world.
	uint64 LastAnchor = 0;
	/// Records the policy selected for the mod extension world.
	FWorldPolicy Policy;
	/// Shared session state used by the mod extension world.
	TSharedPtr<const FModExtensionSession> Session;
	/// Shared channels state used by the mod extension world.
	TMap<FName, TSharedPtr<FChannel>> Channels;
	/// Lookup table for compatible hooks maintained by the mod extension world.
	TMap<FName, Mod::Extension::FDefinition> CompatibleHooks;
	/// Event callbacks kept until the World can dispatch them.
	TArray<TUniqueFunction<void()>> QueuedEvents;
	/** @brief Weak Unreal object reference for the blueprint calls in the mod
	 * extension world.
	 */
	TMap<TPair<FName, TWeakObjectPtr<UClass>>, TSharedPtr<const Mod::API::FBlueprintCall>> BlueprintCalls;
	/// Lookup table for slots maintained by the mod extension world.
	TMap<FName, Mod::Extension::FContentSlot> Slots;
	/// Selected content candidates indexed by logical slot and item.
	TMap<FContentKey, Mod::Extension::FResolvedContent> Contents;
	/// Strong references that retain the content currently in use.
	TArray<TStrongObjectPtr<UObject>> ContentLeases;
	/// Collection of pending content tracked by the mod extension world.
	TSet<FContentKey> PendingContent;
	/// Collection of loading content tracked by the mod extension world.
	TSet<FContentKey> LoadingContent;
	/// Collection of mods tracked by the mod extension world.
	TArray<FMod> Mods;
	/// Lookup table for instances maintained by the mod extension world.
	TMap<FObjectKey, int32> Instances;
	/// Lookup table for services maintained by the mod extension world.
	TMap<FName, FServiceEntry> Services;
	/// Lookup table for callers maintained by the mod extension world.
	TMap<FObjectKey, Mod::API::FCaller> Callers;
	/// Borrowed frame for the Blueprint behavior currently executing.
	Mod::Extension::FBlueprintBehaviorFrame* BlueprintBehavior = nullptr;
	/// Lookup table for native callers maintained by the mod extension world.
	TMap<FObjectKey, Mod::API::FNativeContext> NativeCallers;
	/// Caller and native context for one behavior and player scope.
	struct FBehaviorPlayerCaller
	{
		/// Records the caller selected for the behavior player caller.
		Mod::API::FCaller Caller;
		/// Records the context selected for the behavior player caller.
		Mod::API::FNativeContext Context;
	};
	/** @brief Lookup table for behavior player callers maintained by the mod
	 * extension world.
	 */
	TMap<TPair<FObjectKey, FName>, FBehaviorPlayerCaller> BehaviorPlayerCallers;
	/// Records the last behavior event selected for the mod extension world.
	uint64 LastBehaviorEvent = 0;
	/// Records the API scope selected for the mod extension world.
	Mod::API::FScope APIScope;
	/// Borrowed registry owned by the game instance API subsystem.
	Mod::API::FRegistry* APIRegistry = nullptr;
	/** @brief Weak Unreal object reference for the API host owner in the mod
	 * extension world.
	 */
	TWeakObjectPtr<UModAPIHostSubsystem> APIHostOwner;
	/// Lookup table for anchors maintained by the mod extension world.
	TMap<FName, FAnchor> Anchors;
	/** @brief Weak Unreal object reference for the removed anchors in the mod
	 * extension world.
	 */
	TArray<TPair<FName, TWeakObjectPtr<ULevel>>> RemovedAnchors;
	/// Collection of patches tracked by the mod extension world.
	TArray<FPatch> Patches;
	/// Collection of applied tracked by the mod extension world.
	TArray<FAppliedPatch> Applied;
	/// Lookup table for patch data maintained by the mod extension world.
	TMap<FContentKey, TPair<int32, uint64>> PatchData;
};
