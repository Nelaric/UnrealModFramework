// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionSubsystem.h
 * @brief Dispatches World extension points and manages subscriptions.
 * @details Part of the ModAPI module.
 */
#pragma once

#include "ModAPIObject.h"
#include "ModExtension.h"
#include "ModExtensionABI.h"
#include "ModLoader.h"
#include "Subsystems/WorldSubsystem.h"

#include "ModExtensionSubsystem.generated.h"

class UDataAsset;
class ULevel;
class ULocalPlayer;
class UModBehavior;
class UModInstance;
class FModBehaviorEvent;
struct FModExtensionToken;
class USceneComponent;
struct FModExtensionWorld;
struct FModPayloadObject;

namespace Mod::Extension
{
class FModNetworkHandshake;
class FModExtensionSave;

/// A stable key for content selected by a game-defined slot.
using FContentKey = TPair<FName, FName>;

/// The result of resolving a logical content ID.
enum class EContentStatus : uint8
{
	/// The content could not resolve.
	Missing,
	/// The selected action is disable.
	Disabled,
	/// The selected asset is ready.
	Available,
};

/// The winning content and its provenance, valid in the current World.
struct FResolvedContent
{
	/// Whether this key is ready, disabled or unavailable.
	EContentStatus Status = EContentStatus::Missing;
	/// Winning Mod ID, empty for assets supplied by the game.
	FString ModId;
	/// Selected asset path when content is available.
	FSoftObjectPath Path;
	/// Candidate descriptions for resolving conflicts or logging failures.
	TArray<FString> Candidates;
	/// Whether the game supplied the asset after the selected asset failed.
	bool bUsedFallback = false;
};

/// Host rules for one slot, including its base game defaults.
struct FContentSlot
{
	/// Address of the asset type accessed through the content slot.
	UClass* AssetType = nullptr;
	/// Lookup table for defaults maintained by the content slot.
	TMap<FName, FSoftObjectPath> Defaults;
	/// Whether the provide operation is permitted.
	bool bAllowProvide = true;
	/// Whether the replace operation is permitted.
	bool bAllowReplace = false;
	/// Allows replacement of an ID supplied by a declared dependency.
	bool bAllowReplaceProvided = false;
	/// Whether the disable operation is permitted.
	bool bAllowDisable = false;
	/// Whether this entry must be available for the enclosing operation.
	bool bRequired = true;
	/// Optional host asset used when an optional winner cannot be loaded.
	FSoftObjectPath Fallback;
	/// Applies game-specific rules to loaded assets on the game thread.
	TFunction<bool(const UObject&)> ValidateAsset;
	/// Loads optional content on first resolution instead of at the gate.
	bool bLoadOnDemand = false;
};

/// Game-owned authorization and conflict choices for one World.
struct FNativeObjectRule
{
	/// The exact exported World view shared with the native Mod.
	FName TypeId;
	/// Grant required to use this alias.
	FName Permission;
	/// Live object offered by this alias, when configured.
	TWeakObjectPtr<UObject> Object;
	/// Exact class path offered for loading or creation, when configured.
	FSoftClassPath Class;
	/// Whether this alias may construct a plain UObject.
	bool bCreate = false;
	/// Whether a Mod may keep the object alive through a strong reference.
	bool bRetain = false;
	/// Whether this alias permits only const exported calls.
	bool bReadOnly = true;
};

/// An explicitly offered native local-player provider.
struct FNativePlayerRule
{
	/// The exact exported local-player provider type.
	FName TypeId;
	/// Grant required to use this alias.
	FName Permission;
	/// The local player scoped to this World.
	TWeakObjectPtr<ULocalPlayer> Player;
};

/// Rules supplied by the game before preparing a World.
struct FWorldPolicy
{
	/// Overrides admission grants for named Mods at first World preparation.
	TMap<FString, TSet<FName>> Grants;
	/// Explicit names and grants for native object lookup and construction.
	TMap<FName, FNativeObjectRule> NativeObjects;
	/// Explicit aliases for generated local-player provider calls.
	TMap<FName, FNativePlayerRule> NativePlayers;
	/// Restricts participation when the set is populated.
	TSet<FString> EnabledMods;
	/// Explicit winner per slot and logical ID. Empty selects the base game.
	TMap<FContentKey, FString> ContentWinners;
	/// An explicit filter also supports a session with zero enabled mods.
	Mod::Loader::FPackageSelection Selection;
	/// Optional authoritative fingerprint to match before opening gameplay.
	FString ExpectedGameplayDigest;
	/// Resolves an admitted archive to a stable gameplay release ID.
	TFunction<FString(const Mod::Loader::FMountedPackage&)> GameplayReleaseId;
	/// Optional host admission check before loading extension resources.
	TFunction<bool(FString&)> ValidatePreparation;
	/// Stages validated save data against resolved logical content.
	TFunction<bool(FString&)> StageSavedState;
};

/// Publication state of a subscription token.
enum class ESubscriptionStatus : uint8
{
	/// The token has expired, was removed, or its batch was rejected.
	Inactive,
	/// The requested handler is waiting for the dispatch boundary.
	Pending,
	/// The handler belongs to the current published snapshot.
	Active,
};

/// Host-owned operations enabled for an anchor.
struct FPatchAnchorRules
{
	/// Authorizes spawning a Mod Actor in this anchor's level.
	bool bAllowSpawnActor = true;
	/// Optional registered scene component approved as an attachment parent.
	TWeakObjectPtr<USceneComponent> Attachment;
	/// Optional UDataAsset subclass accepted by the anchor's data registry.
	UClass* DataAssetType = nullptr;
};

/// Provenance for an effect created by the current World Patch plan.
struct FPatchOrigin
{
	/// Package that requested the Actor.
	FString ModId;
	/// ID declared by that package.
	FName PatchId;
	/// Exact archive SHA-256 for the applied revision.
	FString Revision;
	/// Host-defined anchor identity.
	FName Anchor;
	/// Generation of the World that produced the Actor.
	uint64 WorldGeneration = 0;
	/// Generation of the anchor activation that owns the effect.
	uint64 AnchorGeneration = 0;
};

/// An asset registered by an active World Patch.
struct FPatchData
{
	/// Weak reference to the asset in the active data registration.
	TWeakObjectPtr<UDataAsset> Asset;
	/// Owning package revision and anchor activation.
	FPatchOrigin Origin;
};

/// Describes why an extension World lost its gameplay gate.
struct FWorldFailure
{
	/// Stable reason for closing the plan.
	Mod::API::EError Error = Mod::API::EError::None;
	/// Human-readable origin and failure details.
	FString Detail;
	/// A new process is required to release uncertain state.
	bool bRestartRequired = false;
};

/// Receives an extension failure after gameplay entry points are closed.
DECLARE_DELEGATE_OneParam(FOnWorldFailure, const FWorldFailure&);

/// Describes a precompiled cross-Mod service supplied by one Mod instance.
struct FService
{
	/// Published service ID in the owning World.
	FName Id;
	/// Published provider type exposed by the service.
	FName TypeId;
	/// Canonical major.minor.patch version used by dependent Mods.
	FString Version;
	/// Generated calling-table signature.
	FString Signature;
	/// Required host grant for a restricted service.
	FName Permission;
};

} // namespace Mod::Extension

/// Prepares and owns the extension plan for a single game World.
UCLASS(MinimalAPI)
class UModExtensionSubsystem final : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** @brief Defines a content slot on the game thread before Prepare.
	 * @param Id Stable slot identifier.
	 * @param Slot Host defaults and allowed operations.
	 * @return Whether the slot was installed.
	 */
	MODAPI_API bool DefineContentSlot(FName Id, Mod::Extension::FContentSlot Slot);
	/** @brief Registers an anchor on the game thread.
	 * @param Id Stable anchor identifier.
	 * @param Level Owning level in this World.
	 * @param Transform The spawn transform for admitted patches.
	 * @param Permission Host grant required to use the anchor.
	 * @param Rules Effects the host allows at this anchor.
	 * @return Whether the anchor and required patches were accepted.
	 */
	MODAPI_API bool RegisterAnchor(FName Id, ULevel& Level, const FTransform& Transform, FName Permission,
	                               Mod::Extension::FPatchAnchorRules Rules = {});
	/** @brief Releases one anchor's effects at a game-thread safe point.
	 * @param Id Identifier used to select the ID.
	 * @param Level Level supplied for the current operation.
	 */
	MODAPI_API void RemoveAnchor(FName Id, ULevel& Level);
	/** @brief Reports the provenance of a tracked Patch Actor or component.
	 * @param Effect Effect supplied for the current operation.
	 * @return The patch origin, if available.
	 */
	MODAPI_API TOptional<Mod::Extension::FPatchOrigin> GetPatchOrigin(const UObject& Effect) const;
	/** @brief Reads active Patch data and provenance on the game thread.
	 * @param Anchor Anchor supplied for the current operation.
	 * @param DataId Identifier used to select the data.
	 * @return Patch data result for patch data.
	 */
	MODAPI_API Mod::Extension::FPatchData ResolvePatchData(FName Anchor, FName DataId) const;
	/** @brief Prepares mounted extensions on the game thread.
	 * @param Policy Grants and explicit content winner choices for this World.
	 * @param OutError Failure reason when preparation closes the World plan.
	 * @return Whether the game can open its gameplay gate.
	 * @details Prepare once for a new World. A failure leaves the plan
	 * closed, and a failure after a committed Patch can require restart.
	 */
	MODAPI_API bool Prepare(Mod::Extension::FWorldPolicy Policy, FString& OutError);
	/** @brief Reports whether this World may start extension-aware gameplay.
	 * @return True when the ready condition holds.
	 */
	MODAPI_API bool IsReady() const;
	/** @brief Returns the published plan digest on the game thread, or an empty
	 * ID.
	 * @return Text result for gameplay digest.
	 */
	MODAPI_API FString GetGameplayDigest() const;
	/** @brief Copies the selected package revisions for game save metadata.
	 * @return Map result for package revisions.
	 */
	MODAPI_API TMap<FString, FString> GetPackageRevisions() const;
	/** @brief Returns the terminal extension failure on the game thread, if any.
	 * @return World failure result for failure.
	 */
	MODAPI_API Mod::Extension::FWorldFailure GetFailure() const;
	/** @brief Installs a game-thread callback for the terminal failure of this
	 * World.
	 * @param Handler Handler supplied for the current operation.
	 */
	MODAPI_API void SetFailureHandler(Mod::Extension::FOnWorldFailure Handler);
	/** @brief Returns whether this World accepted an authoritative plan digest.
	 * @param Digest Digest supplied for the current operation.
	 * @return True when the gameplay digest condition holds.
	 */
	MODAPI_API bool MatchesGameplayDigest(const FString& Digest) const;
	/** @brief Resolves the selected content and provenance in this World.
	 * @param Slot Game-defined content slot.
	 * @param Id Logical ID within the slot.
	 * @return Selected, disabled or missing content.
	 * @details Game Thread only. On-demand content may load synchronously.
	 */
	MODAPI_API Mod::Extension::FResolvedContent ResolveContent(FName Slot, FName Id) const;
	/** @brief Registers a callback against a published World extension.
	 * @param Owner Current Mod instance authorized for the registration.
	 * @param Id Published Hook or Event ID.
	 * @param Signature Expected signature, or empty to use the package's
	 * declared dependency on the same signature.
	 * @param Handler Callback, stage and requested operations.
	 * @return A subscription token or a validation error.
	 * @details Inside dispatch, publication is deferred to the outermost
	 * boundary. GetSubscriptionStatus reports whether the token is active.
	 */
	MODAPI_API TModResult<Mod::Extension::FSubscription>
	Register(UModInstance& Owner, FName Id, const FString& Signature, Mod::Extension::FHandler Handler);
	/** @brief Withdraws a subscription owned by this Mod.
	 * @param Owner Mod instance that registered the callback.
	 * @param Token Token issued for the current World generation.
	 * @details Removal normally publishes at a dispatch boundary. Events
	 * with immediate removal can skip the listener in the active snapshot.
	 */
	MODAPI_API void Unregister(UModInstance& Owner, const Mod::Extension::FSubscription& Token);
	/// Reports the token's publication state on the game thread.
	MODAPI_API Mod::Extension::ESubscriptionStatus
	/** @brief Reports the token's publication state on the game thread.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Token Token supplied for the current operation.
	 * @return Subscription status result for subscription status.
	 */
	GetSubscriptionStatus(const UModInstance& Owner, const Mod::Extension::FSubscription& Token) const;
	/** @brief Publishes a service from this mod's registration callback.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Service Service supplied for the current operation.
	 * @param Instance Instance supplied for the current operation.
	 * @return Result containing the requested value or an API error.
	 */
	MODAPI_API TModResult<void> Provide(UModInstance& Owner, const Mod::Extension::FService& Service,
	                                    UObject* Instance);
	/** @brief Revokes the named service owned by this mod on the game thread.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Id Identifier used to select the ID.
	 */
	MODAPI_API void Withdraw(UModInstance& Owner, FName Id);
	/** @brief Obtains a generated, revocable service binding on the game thread.
	 * @param Consumer Mod instance requesting access to the service.
	 * @param Id Identifier used to select the ID.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @return Result containing the object binding or an API error.
	 */
	MODAPI_API TModResult<Mod::API::FObjectBinding> Bind(UModInstance& Consumer, FName Id, FName TypeId,
	                                                     const TCHAR* Signature);
	/** @brief Inspects one active native Mod's own objects on the Game Thread.
	 * @param ModId The admitted Mod owning the object and reflection code.
	 * @param Request A V2 request with bounded caller-owned input.
	 * @param Reply The destination buffer and number of bytes returned.
	 * @return A native extension status.
	 */
	MODAPI_API uint32 ReflectNativeMod(const FString& ModId, const UMF_NativeReflectionRequestV2& Request,
	                                   UMF_NativeReflectionReplyV2& Reply);
	/// Stops entry and releases resources once in-flight callbacks return.
	MODAPI_API void Stop();

public:
	/** @brief Sets up the World extension state and engine delegates.
	 * @param Collection Collection supplied for the current operation.
	 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/// Drains World extension state and releases the engine delegates.
	virtual void Deinitialize() override;
	/** @brief Prepares extensions on startup for an eligible standalone World.
	 * @param World World entering play.
	 * @details Requires a GameInstance and automatic startup preparation.
	 */
	virtual void OnWorldBeginPlay(UWorld& World) override;
	/** @brief Dispatches a float Hook through the generated endpoint.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Endpoint Generated Hook endpoint bound to this World's dispatch
	 * state.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Core Borrowed callable for the original operation.
	 * @param ValidateInput Predicate applied to input supplied by a handler.
	 * @param ValidateResult Predicate applied before accepting a handler result.
	 * @return Hook result containing the final value or its error.
	 */
	static MODAPI_API Mod::Extension::FHookResult Invoke(UObject& Source, FName Id, Mod::Extension::FEndpoint& Endpoint,
	                                                     float Value,
	                                                     TFunctionRef<Mod::Extension::FCoreResult(float)> Core,
	                                                     TFunctionRef<bool(float)> ValidateInput,
	                                                     TFunctionRef<bool(float)> ValidateResult);
	/** @brief Publishes a float Event through the generated endpoint.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Endpoint Endpoint supplied for the current operation.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return API status indicating success or the reported failure.
	 */
	static MODAPI_API Mod::API::EError Emit(UObject& Source, FName Id, Mod::Extension::FEndpoint& Endpoint,
	                                        float Value);
	/** @brief Runs the typed Hook in the source's World.
	 * @tparam T Generated scalar or payload type.
	 * @param Source Live object defining the dispatch scope.
	 * @param Id Published Hook ID.
	 * @param Endpoint Cache owned by the call site and updated on this call.
	 * @param Value Initial input to the operation.
	 * @param Core Synchronous host operation.
	 * @param ValidateInput Checks an input offered by a Mod.
	 * @param ValidateResult Checks a result offered by a Mod.
	 * @return Dispatch result including cancellation and commit state.
	 * @details Use on the Game Thread. A missing or new World plan calls
	 * Core directly. So does an authority-only Hook on a client.
	 */
	template <class T>
	static MODAPI_API Mod::Extension::THookResult<T>
	InvokeScalar(UObject& Source, FName Id, Mod::Extension::FEndpoint& Endpoint, T Value,
	             TFunctionRef<Mod::Extension::TCoreResult<T>(T)> Core, TFunctionRef<bool(T)> ValidateInput,
	             TFunctionRef<bool(T)> ValidateResult);
	/** @brief Publishes a typed Event to the source's ready World.
	 * @tparam T Generated scalar or payload type.
	 * @param Source Live publisher. A Mod publisher needs a publish grant.
	 * @param Id Published Event ID.
	 * @param Endpoint Call-site cache updated by dispatch.
	 * @param Value Payload matching the channel contract.
	 * @return None for immediate dispatch or queue acceptance, or an error.
	 * @details A queued delivery may be dropped if its source, payload or
	 * World expires before the next tick.
	 */
	template <class T>
	static MODAPI_API Mod::API::EError EmitScalar(UObject& Source, FName Id, Mod::Extension::FEndpoint& Endpoint,
	                                              T Value);
	/** @brief Runs a float Hook for a Blueprint caller and declared point.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Hook result result for invoke blueprint.
	 */
	MODAPI_API Mod::Extension::FHookResult InvokeBlueprint(UObject& Source, FName Id, float Value);
	/** @brief Dispatches the selected scalar Hook from Blueprint code.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @tparam T Value type carried or operated on by this template.
	 * @return Hook result result for invoke blueprint scalar.
	 */
	template <class T> Mod::Extension::THookResult<T> InvokeBlueprintScalar(UObject& Source, FName Id, T Value);
	/** @brief Publishes a scalar event from a Blueprint source.
	 * @param Source Object used to resolve the publishing scope.
	 * @param Id Published event identifier from the generated contract.
	 * @param Value Scalar copied into the event payload.
	 * @tparam T Scalar representation declared for the event.
	 * @return Status from the generated event dispatch.
	 */
	template <class T> Mod::API::EError PublishBlueprintScalar(UObject& Source, FName Id, T Value);
	/** @brief Publishes a float event from a Blueprint source.
	 * @param Source Object used to resolve the publishing scope.
	 * @param Id Published event identifier from the generated contract.
	 * @param Value Float copied into the event payload.
	 * @return Status from the generated event dispatch.
	 */
	MODAPI_API Mod::API::EError PublishBlueprint(UObject& Source, FName Id, float Value);
	/** @brief Routes a reflected Blueprint payload through a Hook point.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Payload supplied to the mod extension subsystem.
	 * @return Hook result result for invoke blueprint payload.
	 */
	Mod::Extension::THookResult<Mod::Extension::FPayload> InvokeBlueprintPayload(UObject& Source, FName Id,
	                                                                             Mod::Extension::FPayload Value);
	/** @brief Resolves a native service object for an authorized Mod instance.
	 * @param Consumer Mod instance requesting access to the service.
	 * @param Id Identifier used to select the ID.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param OutContext Receives the context for the authorized native object
	 * access.
	 * @param OutObject Receives the native object token when binding succeeds.
	 * @return True when the requested service supplies an authorized binding.
	 */
	bool AcquireNativeService(UModInstance& Consumer, FName Id, FName TypeId, const TCHAR* Signature,
	                          uint64& OutContext, uint64& OutObject);
	MODAPI_API TModResult<Mod::Extension::FSubscription>
	/** @brief Registers a Blueprint callback against an active extension point.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Id Identifier used to select the ID.
	 * @param Key Key used to identify the entry within the current scope.
	 * @param Function Reflected callback name on the supplied Mod behavior.
	 * @param Stage Dispatch stage at which the callback or action applies.
	 * @param Operation Operation requested for this call or registration.
	 * @param Order Order supplied for the current operation.
	 * @param CancelValue Value offered when the requested operation cancels a
	 * Hook.
	 * @return Owned subscription token, or the reported registration error.
	 */
	RegisterBlueprint(UModInstance& Owner, FName Id, FName Key, FName Function, Mod::Extension::EStage Stage,
	                  Mod::Extension::EOperation Operation, Mod::Extension::FOrder Order, float CancelValue);

	/** @brief Registers a Blueprint behavior override during World preparation.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Id Identifier used to select the ID.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param Function Function supplied for the current operation.
	 * @param Stage Dispatch stage at which the callback or action applies.
	 * @param SourceType Source type supplied for the current operation.
	 * @return API status indicating success or the reported failure.
	 */
	Mod::API::EError RegisterBlueprintBehavior(UObject& Owner, FName Id, const TCHAR* Signature, FName Function,
	                                           Mod::Extension::EStage Stage, FName SourceType);

	/** @brief Returns the active behavior callback's opaque source view.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param OutSource Destination for the source.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool GetBlueprintBehaviorSource(UObject& Owner, FName TypeId, const TCHAR* Signature, FModPayloadObject& OutSource);

	/** @brief Finds a behavior target through the game-authored World alias
	 * policy.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Alias Alias supplied for the current operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param bPlayerProvider Whether to apply the player provider behavior.
	 * @param Context Context supplied for the current operation.
	 * @param Object Object supplied for the current operation.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool FindBlueprintBehaviorObject(UObject& Owner, FName Alias, FName TypeId, bool bPlayerProvider, uint64& Context,
	                                 uint64& Object);
	/** @brief Registers a delegate on an authorized behavior.
	 * @param Behavior Behavior supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param SourceType Source type supplied for the current operation.
	 * @param Delegate Delegate supplied for the current operation.
	 * @param Token Token supplied for the current operation.
	 * @return API status indicating success or the reported failure.
	 */
	Mod::API::EError BindBlueprintBehaviorEvent(UModBehavior& Behavior, FName Id, const TCHAR* Signature,
	                                            FName SourceType, const FModBehaviorEvent& Delegate,
	                                            FModExtensionToken& Token);
	/** @brief Removes a registration belonging to the behavior.
	 * @param Behavior Behavior supplied for the current operation.
	 * @param Token Token supplied for the current operation.
	 */
	void UnbindBlueprintBehaviorEvent(UModBehavior& Behavior, const FModExtensionToken& Token);

	/** @brief Invokes the active synchronous Blueprint Wrap continuation.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @return API status indicating success or the reported failure.
	 */
	Mod::API::EError ContinueBlueprintBehavior(UObject& Owner);

protected:
	/** @brief Handles does support world type for the mod extension subsystem.
	 * @param WorldType World type supplied for the current operation.
	 * @return True for Game, Play In Editor, and Game Preview Worlds.
	 */
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
	/** @brief Removes the subscription if it belongs to the supplied owner.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Token Token supplied for the current operation.
	 * @param Target Target supplied for the current operation.
	 */
	void UnregisterOwned(UObject& Owner, const Mod::Extension::FSubscription& Token, const UObject* Target);
	friend class UModAPIHostSubsystem;
	friend class Mod::Extension::FModNetworkHandshake;
	friend class Mod::Extension::FModExtensionSave;
	/** @brief Stops extension activity when the owning World tears down.
	 * @param World World whose extension or API state is being accessed.
	 */
	void OnWorldTearDown(UWorld* World);
	/** @brief Advances pending World extension work at the start of a tick.
	 * @param World World whose extension or API state is being accessed.
	 * @param TickType Tick type supplied for the current operation.
	 * @param DeltaSeconds Elapsed time for the current tick, in seconds.
	 */
	void OnWorldTickStart(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	/** @brief Retires effects and registrations tied to a removed level.
	 * @param Level Level supplied for the current operation.
	 * @param World World whose extension or API state is being accessed.
	 */
	void OnLevelRemoved(ULevel* Level, UWorld* World);
	/** @brief Validates and installs a handler within the owner's scope.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Id Identifier used to select the ID.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param Handler Handler supplied for the current operation.
	 * @return Subscription identifying the installed handler, or an API error.
	 */
	TModResult<Mod::Extension::FSubscription> RegisterOwned(UObject& Owner, FName Id, const FString& Signature,
	                                                        Mod::Extension::FHandler Handler);
	/** @brief Reads the permission restrictions associated with a Mod.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Grants Grants supplied for the current operation.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool GetCallerGrants(const UModInstance& Owner, TOptional<TSet<FName>>& Grants) const;
	/// Shared extension state kept alive by active World operations.
	TSharedPtr<FModExtensionWorld> State;
	/// Delegate handle used to detach World teardown notifications.
	FDelegateHandle TearDownHandle;
	/// Delegate handle used to detach World tick notifications.
	FDelegateHandle TickHandle;
	/// Delegate handle used to detach level removal notifications.
	FDelegateHandle LevelRemovedHandle;
};
