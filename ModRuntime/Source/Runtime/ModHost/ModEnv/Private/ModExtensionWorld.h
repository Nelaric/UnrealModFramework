// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionWorld.h
 * @brief Holds World plans and dispatch state for ModAPI.
 * @details Part of the ModEnv module.
 */
#pragma once

#include "ModAPINative.h"
#include "ModEnvironmentHost.h"
#include "ModExtensionSubsystem.h"
#include "ModLoader.h"
#include "ModInstance.h"

/// Logs preparation failures and subscription publication for a World.
DECLARE_LOG_CATEGORY_EXTERN(LogModExtensionWorld, Log, All);
/// Logs requests and readiness at the World subsystem boundary.
DECLARE_LOG_CATEGORY_EXTERN(LogModExtensionHost, Log, All);

class AActor;
class UModAPIHostSubsystem;
namespace Mod::API
{
struct FLocalPlayerCaller;
} // namespace Mod::API
namespace Mod::Extension
{
struct FModEventRequest;
} // namespace Mod::Extension

struct FModExtensionSession;

/// Owns dispatch, service, content, and patch state for one World.
struct FModExtensionWorld : TSharedFromThis<FModExtensionWorld>, Mod::API::IServiceScope
{
	/// Pairs a logical content slot with the item requested from it.
	using FContentKey = Mod::Extension::FContentKey;
	/// Keeps pending subscriptions and the published dispatch snapshot.
	using FChannel = Mod::Extension::FChannel;
	/// Captures package selection and the host rules for one World plan.
	using FWorldPolicy = Mod::Extension::FWorldPolicy;

	/// Phases of a World extension session from setup through teardown.
	enum class EPhase : uint8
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

	/// Keeps one admitted Mod and the instances it uses in this World.
	struct FMod
	{
		/// Pins package metadata through the Mod's closing callbacks.
		TSharedPtr<const Mod::Loader::FMountedPackage> Package;
		/// Program retained by the GameInstance for all Worlds.
		TSharedPtr<Mod::Extension::FModProgram> Program;
		/// One receiver per concrete implementation, including persistent owners.
		TArray<Mod::Extension::FModReceiver> Instances;
		/// Number owed closing callbacks, including a partly registered instance.
		int32 RegisteredInstances = 0;
		/// Only successfully activated scopes are retired during rollback.
		bool bActivated = false;

		/** @brief Read the revision selected when this session pinned the package.
		 * @return Revision string borrowed from the mounted package.
		 */
		const FString& GetRevision() const
		{
			return Package->GetRevision();
		}
	};

	/** @brief Look up a receiver within its own package and World.
	 * @param Owner Registration object associated with the implementation.
	 * @return Borrowed receiver while the World plan is live, or null if
	 * absent.
	 */
	const Mod::Extension::FModReceiver* FindReceiver(const UObject& Owner) const;
	/** @brief Resolve a handle in the lifecycle receiver's authorized provider
	 * set.
	 * @param Owner Registered instance whose providers may supply the object.
	 * @param Token Object token to resolve in this World.
	 * @return Live provider context identifier, or zero if no provider owns the
	 * token.
	 */
	uint64 FindProviderContext(UObject& Owner, uint64 Token) const;
	/** @brief Stage a declared callback or commit a manual event after
	 * RegisterOwned succeeds.
	 * @param Mod Admitted package and program used for delivery.
	 * @param Receiver Activated implementation that owns the registration.
	 * @param Callback Published operation, signature, phase and ordering
	 * request.
	 * @param Error Binding diagnostic identifying the package, class and
	 * operation.
	 * @param Event Manual handler and registration result, or null for a
	 * declared callback. The host may consume the supplied handler.
	 * @return True if the channel accepted the binding and any manual receipt
	 * was installed.
	 */
	bool RegisterCallback(FMod& Mod, const Mod::Extension::FModReceiver& Receiver,
	                      const Mod::Env::FCallbackDesc& Callback, FString& Error,
	                      Mod::Extension::FModEventRequest* Event = nullptr);

	/// Snapshot of one game-owned patch anchor and its admission rules.
	struct FAnchor
	{
		/// Owns effects placed at this anchor and can stream out independently.
		TWeakObjectPtr<ULevel> Level;
		/// World-space placement used for spawn and component attachment.
		FTransform Transform;
		/// Grant a Mod must have before it can apply a patch here.
		FName Permission;
		/// Distinguishes successive registrations of the same anchor name.
		uint64 Generation = 0;
		/// Allowed operations and the attachment or asset constraints.
		Mod::Extension::FPatchAnchorRules Rules;
		/// Retains the class accepted by this anchor's data registration rule.
		TStrongObjectPtr<UClass> DataAssetType;
	};

	/// Prepared Mod patch awaiting a compatible World anchor.
	struct FPatch
	{
		/// Mod that owns the patch and supplies its grants and dependencies.
		FString ModId;
		/// Copied manifest declaration for the operation and target anchor.
		Mod::Loader::FWorldPatch Definition;
		/// Verified archive SHA-256 recorded in the patch origin.
		FString Revision;
		/// Pins the validated actor class, component class or data asset.
		TStrongObjectPtr<UObject> Asset;
		/// Qualified patch IDs from explicit order and service requirements.
		TArray<FString> RequiredPatches;
		/// Deadline in platform seconds. Zero leaves the wait unbounded.
		double AnchorDeadline = 0;
		/// The first observed anchor disables the initial wait deadline.
		bool bFoundAnchor = false;
	};

	/// Applied effect tracked against the issuing anchor generation.
	struct FAppliedPatch
	{
		/// Index into the World plan, stable while effects are applied.
		int32 PatchIndex = INDEX_NONE;
		/// Identifies the exact anchor registration that owns this effect.
		uint64 AnchorGeneration = 0;
		/// Observed effect or data asset, which may expire before cleanup.
		TWeakObjectPtr<UObject> Effect;
		/// Qualified predecessor IDs used to remove dependent effects.
		TArray<FString> DependsOn;
	};

	/// Owns a registered service and its provider while the entry is active.
	struct FServiceProvider
	{
		/// Owner of a Mod-supplied service, required to stay live.
		TWeakObjectPtr<UModInstance> Owner;
		/// Provider Mod checked against a consumer's declared dependency.
		FString ModId;
		/// Published version, type, signature and access grant.
		Mod::Extension::FService Definition;
		/// RAII registration handle that revokes the provider on release.
		Mod::API::FRegistration Registration;
		/// Pins the implementation object for the lifetime of the service.
		TStrongObjectPtr<UObject> Target;
		/// Index of the owning patch, or INDEX_NONE for a Mod instance.
		int32 PatchIndex = INDEX_NONE;
		/// Anchor registration owning a patch service. Zero for Mod services.
		uint64 AnchorGeneration = 0;

		/** @brief Checks whether the provider still has a registration owner.
		 * @return Patch providers are tracked by the applied patch. A Mod
		 * provider requires a live instance.
		 */
		bool HasRegistrationOwner() const
		{
			return PatchIndex != INDEX_NONE || Owner.IsValid();
		}
	};

	/** @brief Retains the identity used in patch origins and subscriptions.
	 * @param InWorld World that owns the extension state.
	 * @param InWorldId Process-unique identity issued by the subsystem.
	 */
	explicit FModExtensionWorld(UWorld& InWorld, uint64 InWorldId);
	/** @brief Builds, publishes and announces the World plan in that order.
	 * @param InPolicy Host policy captured for this World.
	 * @param OutError Receives a diagnostic when preparation fails.
	 * @pre Called on the Game Thread in New with a retained World state.
	 * @return True if the plan stays Ready through native notification.
	 * @failure Records a failed preparation and drains on leaving the
	 * outermost dispatch frame, or reports that a callback already closed it.
	 */
	bool Prepare(FWorldPolicy&& InPolicy, FString& OutError);
	/** @brief Replaces the channel catalog and validates reflected payloads.
	 * @param Definitions Generated extension points and compatibility aliases.
	 * @param Error Receives the first invalid ID, payload or alias diagnostic.
	 * @return True if the complete catalog is installed.
	 * @note A rejected catalog may have installed a prefix. Preparation drains.
	 */
	bool InstallDefinitions(TArray<Mod::Extension::FDefinition> Definitions, FString& Error);
	/** @brief Resolves a canonical extension ID or a compatibility alias.
	 * @param Id Published identifier of the extension point.
	 * @return Borrowed definition until catalog replacement, or nullptr.
	 */
	const Mod::Extension::FDefinition* FindDefinition(FName Id) const;
	/** @brief Resolves aliases to their canonical dispatch channel.
	 * @param Id Published identifier of the extension point.
	 * @return Shared channel, or empty when no channel can dispatch the ID.
	 */
	TSharedPtr<FChannel> FindChannel(FName Id) const;
	/** @brief Restricts an inherited subscription to its Blueprint receiver.
	 * @param Definition Base extension point supplying the declared receiver.
	 * @param TypeId ID of the derived Blueprint World type.
	 * @param OutSignature Receives the registered signature of TypeId.
	 * @param Handler Receives a receiver predicate evaluated at dispatch.
	 * @return True if a distinct receiver path could be selected.
	 */
	bool RestrictInheritedSource(const Mod::Extension::FDefinition& Definition, FName TypeId, FString& OutSignature,
	                             Mod::Extension::FHandler& Handler) const;
	/** @brief Retains the selected GameInstance session in dependency order.
	 * @param Host Owns the shared session and resolves package admission.
	 * @param Error Receives the startup or restart-required diagnostic.
	 * @return True once the admitted packages are available to the World.
	 */
	bool SelectPackages(UModAPIHostSubsystem& Host, FString& Error);
	/** @brief Stops dispatch and drains the World when the current frames end.
	 * @param Error Error kept if this is the first or a restart escalation.
	 * @param Detail Diagnostic reported to the host.
	 * @param bRestartRequired Also prevents new sessions in this process.
	 */
	void Fail(Mod::API::EError Error, FString Detail, bool bRestartRequired = false);
	/** @brief Hashes the gameplay plan for compatibility across peers.
	 * @return Stable digest, or empty if a package has no gameplay release ID.
	 */
	FString CalculateGameplayDigest() const;
	/** @brief Admit service calls while ready, staging bindings or cleaning up
	 * the matching receiver.
	 * @param Caller Identity compared with the receiver currently in cleanup.
	 * @return True if dispatch depth was incremented. Pair each admission with
	 * FinishDispatch.
	 */
	bool TryEnterService(const Mod::API::FCaller& Caller) override;
	/// On leaving the outermost frame, applies queued changes or drains.
	void FinishDispatch() override;
	/// Delivers queued events while the World stays ready.
	void DispatchQueuedEvents();
	/// Stops new dispatch and releases resources once frames drain.
	void Stop();
	/** @brief Builds all channel snapshots before publishing any of them.
	 * @param Error Receives the first channel build diagnostic.
	 * @failure Discards pending edits and preserves all active snapshots.
	 * @return True when the complete set was published.
	 */
	bool RefreshSnapshots(FString& Error);
	/// Phase of service validation relative to the initial patch application.
	enum class EServiceCheck : uint8
	{
		/// Allows a patch provider whose effect has yet to be applied.
		BeforePatches,
		/// Requires applied patch providers on authority.
		AfterPatches,
	};
	/** @brief Checks all required service dependencies in the selected plan.
	 * @param Error Receives the first unsatisfied dependency diagnostic.
	 * @param Check Controls when patch-backed providers must be live.
	 * @return False with the first missing or incompatible dependency.
	 */
	bool ValidateServices(FString& Error, EServiceCheck Check = EServiceCheck::AfterPatches) const;
	/** @brief Checks if a provider declares a patch-backed service offer.
	 * @param Need Names the provider and the service ID.
	 * @return True for a patch-backed offer in the admitted plan.
	 */
	bool IsPatchService(const Mod::Loader::FServiceDependency& Need) const;
	/** @brief Selects content winners and retains eager assets for the plan.
	 * @param Error Receives a conflict, load or reentrant closure diagnostic.
	 * @return True when all slots have been resolved.
	 */
	bool ResolveContent(FString& Error);
	/** @brief Loads and retains an asset accepted by a configured slot.
	 * @param Key Slot and item pair whose slot must already be configured.
	 * @param Content Selection updated if the fallback is used or both fail.
	 * @param Error Receives a load failure for required content.
	 * @return True for a loaded asset or a missing optional asset.
	 */
	bool LoadContent(const FContentKey& Key, Mod::Extension::FResolvedContent& Content, FString& Error);
	/** @brief Validates patch assets and builds their dependency order.
	 * @param Error Receives the first invalid asset, anchor or dependency.
	 * @return True when the plan can proceed to application.
	 */
	bool PreparePatches(FString& Error);
	/** @brief Applies eligible patches in dependency order on authority.
	 * @param bInitial Requires all required anchors during initial preparation.
	 * @param Error Receives the first failed admission or activation.
	 * @return True when the pass can continue, including any deferred patches.
	 */
	bool ApplyPatches(bool bInitial, FString& Error);
	/** @brief Checks the host anchor's operation and asset constraints.
	 * @param Patch Prepared operation with a validated asset.
	 * @param Anchor Registration supplying the current host constraints.
	 * @return True when the anchor accepts the operation and target type.
	 */
	bool SupportsPatch(const FPatch& Patch, const FAnchor& Anchor) const;
	/** @brief Starts an effect after the caller verifies anchor admission.
	 * @param Index Patch index in the dependency-ordered plan.
	 * @param Anchor Current anchor registration that will own the effect.
	 * @param Error Receives an activation or service registration diagnostic.
	 * @return True once the effect and its services are recorded.
	 * @note A partial actor or component activation can require restart.
	 */
	bool CommitPatch(int32 Index, const FAnchor& Anchor, FString& Error);
	/** @brief Captures the source identity exposed with a patch effect.
	 * @param Index Patch index in the prepared World plan.
	 * @param AnchorGeneration Identity of the registration used by the effect.
	 * @return Mod revision, patch, anchor and World identities.
	 */
	Mod::Extension::FPatchOrigin DescribePatch(int32 Index, uint64 AnchorGeneration) const;
	/** @brief Registers the spawned actor as the patch's service provider.
	 * @param PatchIndex Index of the patch that published the service offers.
	 * @param AnchorGeneration Binds those offers to the specific anchor.
	 * @param Actor Provider retained until the services are revoked.
	 * @param Error Receives the first collision or incompatible service.
	 * @return True once all offers for this patch have been staged.
	 * @note On partial failure, World cleanup revokes the staged prefix.
	 */
	bool RegisterPatchServices(int32 PatchIndex, uint64 AnchorGeneration, AActor& Actor, FString& Error);
	/** @brief Checks the live provider against the consumer's declared need.
	 * @param Dependency Expected provider, type, signature and version range.
	 * @param Consumer Mod whose grants govern consumption.
	 * @return True when the provider is live, compatible and authorized.
	 */
	bool IsServiceAvailable(const Mod::Loader::FServiceDependency& Dependency, const FString& Consumer) const;
	/** @brief Revokes affected services and releases effects in reverse order.
	 * @param AnchorGeneration Removes that anchor's effects and their
	 * dependents. Zero removes all effects.
	 */
	void RevertPatches(uint64 AnchorGeneration = 0);
	/** @brief Checks for a commit record in the current World plan.
	 * @param Index Patch index in the plan.
	 * @param AnchorGeneration Exact registration to which the patch applied.
	 * @return True when the patch and anchor pair is recorded.
	 */
	bool IsPatchApplied(int32 Index, uint64 AnchorGeneration) const;
	/// Removes effects tied to anchors that left the current World.
	void FlushRemovedAnchors();
	/** @brief Reads the session's captured grants for a Mod.
	 * @param ModId Package identifier in the current session.
	 * @return Borrowed restriction from the session. Unset permits published
	 * capabilities. An unknown Mod receives an empty grant set.
	 */
	const TOptional<TSet<FName>>& GetGrantRestriction(const FString& ModId) const;
	/** @brief Applies the session's grant restriction to a permission.
	 * @param ModId Mod that is trying to use the permission.
	 * @param Permission Required grant. NAME_None needs no grant.
	 * @return True if the permission is usable under the session policy.
	 */
	bool HasGrant(const FString& ModId, FName Permission) const;
	/** @brief Reuses or issues the scope-bound caller for a registered owner.
	 * @param Owner Host-owned object key for this World registration.
	 * @param ModId Admitted Mod whose grants are applied to a new caller.
	 * @pre The registry is available and Owner belongs to ModId in this World.
	 * @return Borrowed caller, valid until its map is mutated, or an API error.
	 */
	TModResult<const Mod::API::FCaller*> FindOrCreateAPICaller(const FObjectKey& Owner, const FString& ModId);
	/** @brief Checks the identity of the borrowed registry.
	 * @return True if the host still exposes the borrowed registry.
	 */
	bool HasCurrentAPIRegistry() const;
	/** @brief Keeps the first registration diagnostic for this preparation.
	 * @param Describe Builds the diagnostic only when it will be recorded.
	 * @pre The entry point determines whether to record after reentry.
	 */
	void RecordFirstRegistrationFailure(TFunctionRef<FString()> Describe);
	/** @brief Issues a player-scope caller with the Mod's session grants.
	 * @param Player Local player whose scope the host must resolve.
	 * @param TypeId Published type ID requested by the caller.
	 * @param Signature Expected signature of that type.
	 * @param ModId Package whose grant restriction to apply.
	 * @pre The caller has established that the API host is live.
	 * @return Scope-bound caller or an API error reported by the host.
	 */
	TModResult<Mod::API::FLocalPlayerCaller> OpenLocalPlayer(ULocalPlayer* Player, FName TypeId, const TCHAR* Signature,
	                                                         const FString& ModId) const;
	/** @brief Checks that an instance is indexed and bound to this live World.
	 * @param Instance Candidate active Mod instance or behavior object.
	 * @return True if the object's current World and owner index agree.
	 */
	bool Owns(const UObject& Instance) const;
	/** @brief Looks up an object rule authorized for the registered owner.
	 * @param Owner Object in the World owner index.
	 * @param Alias Host-defined alias requested by the Mod.
	 * @param Type Published World API type expected by the Mod.
	 * @return Borrowed rule, or nullptr if the type or grant does not match.
	 */
	const Mod::Extension::FNativeObjectRule* FindObjectRule(const UObject& Owner, FName Alias, FName Type) const;
	/** @brief Looks up a local player rule authorized for the registered owner.
	 * @param Owner Object in the World owner index.
	 * @param Alias Host-defined alias requested by the Mod.
	 * @param Type Published player API type expected by the Mod.
	 * @return Borrowed rule, or nullptr if the type or grant does not match.
	 */
	const Mod::Extension::FNativePlayerRule* FindPlayerRule(const UObject& Owner, FName Alias, FName Type) const;
	/** @brief Checks liveness and authority independently of dispatch phase.
	 * @param Definition Extension point whose authority rule applies.
	 * @return True for a live World allowed to dispatch this definition.
	 */
	bool CanDispatch(const Mod::Extension::FDefinition& Definition) const;

	/// Weak because the World can start teardown during a callback.
	TWeakObjectPtr<UWorld> World;
	/// Identifies the World in patch origins and subscription tokens.
	const uint64 WorldId;
	/// Dispatch and registration gates read this World lifecycle phase.
	EPhase Phase = EPhase::New;
	/// Includes preparation and active callbacks. Zero permits release.
	int32 DispatchDepth = 0;
	/// Channel edits waiting for an outermost frame to publish snapshots.
	bool bSubscriptionsNeedPublishing = false;
	/// First rejected registration in this preparation, kept for its caller.
	FString PreparationRegistrationError;
	/// Digest of the prepared gameplay plan advertised by a ready World.
	FString GameplayDigest;
	/// Sticky after actor or component activation can produce game effects.
	bool bWorldEffectStarted = false;
	/// First failure, upgraded if a later failure requires process restart.
	Mod::Extension::FWorldFailure Failure;
	/// Reports a failure to the host after the World has drained.
	Mod::Extension::FOnWorldFailure FailureHandler;
	/// Temporarily allows the closing Mod to use its service bindings.
	TOptional<FObjectKey> CleanupOwner;
	/// Permits service consumption during BindExtensions callbacks.
	bool bBindingServices = false;
	/// Allows save admission before readiness while content is staged.
	bool bStagingSavedState = false;
	/// Blocks reentrant cleanup while shutdown callbacks are running.
	bool bReleasingWorldResources = false;
	/// Monotonic identity for anchor replacements in this World.
	uint64 LastAnchor = 0;
	/// Host policy captured once before entering Preparing.
	FWorldPolicy Policy;
	/// Keeps admitted package and GameInstance state through World drain.
	TSharedPtr<const FModExtensionSession> Session;
	/// Canonical extension IDs mapped to their owned dispatch channels.
	TMap<FName, TSharedPtr<FChannel>> Channels;
	/// Compatibility definitions that dispatch through a canonical channel.
	TMap<FName, Mod::Extension::FDefinition> CompatibleHooks;
	/// Event callbacks kept until the World can dispatch them.
	TArray<TUniqueFunction<void()>> QueuedEvents;
	/// Reflected call cache keyed by extension ID and receiver class.
	TMap<TPair<FName, TWeakObjectPtr<UClass>>, TSharedPtr<const Mod::API::FBlueprintCall>> BlueprintCalls;
	/// Host rules for resolving and validating assets in each logical slot.
	TMap<FName, Mod::Extension::FContentSlot> Slots;
	/// Selected content candidates indexed by logical slot and item.
	TMap<FContentKey, Mod::Extension::FResolvedContent> Contents;
	/// Strong references that retain the content currently in use.
	TArray<TStrongObjectPtr<UObject>> ContentLeases;
	/// Selected content awaiting its first on-demand load.
	TSet<FContentKey> PendingContent;
	/// Active loads guarded against reentrant requests for the same item.
	TSet<FContentKey> LoadingContent;
	/// Admitted Mods in the session order used for startup and reverse drain.
	TArray<FMod> Mods;
	/// Maps live owners to their Mod's index in the session order.
	TMap<FObjectKey, int32> Instances;
	/// Registered providers indexed by service ID within this World.
	TMap<FName, FServiceProvider> Services;
	/// World-scope caller and grants for each registered owner.
	TMap<FObjectKey, Mod::API::FCaller> Callers;
	/// Innermost synchronous environment frame. Never survives the Dispatch call.
	Mod::Extension::FModCallFrame* EnvironmentFrame = nullptr;
	/// Native contexts held by the World and retired during drain.
	TMap<FObjectKey, Mod::API::FNativeContext> NativeCallers;
	/// Caller and native context for one behavior and player scope.
	struct FBehaviorPlayerCaller
	{
		/// Player-scope caller with the behavior owner's narrowed grants.
		Mod::API::FCaller Caller;
		/// Native context retired with the owning behavior's bindings.
		Mod::API::FNativeContext Context;
		/// Exact published player binding. Scope-wide provider selection is host-only.
		uint64 Object = 0;
	};
	/// Player bindings cached by behavior owner and host-defined alias.
	TMap<TPair<FObjectKey, FName>, FBehaviorPlayerCaller> BehaviorPlayerCallers;
	/// Last allocated suffix for a World-local Blueprint behavior event.
	uint64 LastBehaviorEvent = 0;
	/// World scope used for providers and callers until cleanup revokes it.
	Mod::API::FScope APIScope;
	/// Borrowed registry owned by the game instance API subsystem.
	Mod::API::FRegistry* APIRegistry = nullptr;
	/// Weak owner checked before reusing the borrowed API registry.
	TWeakObjectPtr<UModAPIHostSubsystem> APIHostOwner;
	/// Live anchor registrations keyed by host-defined name.
	TMap<FName, FAnchor> Anchors;
	/// Anchor removals deferred until the outermost dispatch frame ends.
	TArray<TPair<FName, TWeakObjectPtr<ULevel>>> RemovedAnchors;
	/// Patch plan in dependency order, stable while effects refer to it.
	TArray<FPatch> Patches;
	/// Committed effects in application order, drained in reverse.
	TArray<FAppliedPatch> Applied;
	/// Identifies the committed patch that published a data asset.
	struct FRegisteredPatchData
	{
		/// Index into the World patch plan.
		int32 PatchIndex;
		/// Anchor registration that owns this publication.
		uint64 AnchorGeneration;
	};
	/// Published data keyed by anchor name and data ID.
	TMap<FContentKey, FRegisteredPatchData> PatchData;

private:
	/** @brief Resolves inputs and applies the plan under the preparation frame.
	 * @param Error Receives the diagnostic from the first rejected stage.
	 * @return True when the plan can be published.
	 */
	bool BuildPlan(FString& Error);
	/** @brief Checks service offers and extension signatures against the catalog.
	 * @param Error Receives the first incompatible offer or extension point.
	 * @return True when all admitted packages match the published catalog.
	 */
	bool CheckPackageContracts(FString& Error) const;
	/** @brief Retains persistent instances and creates World-specific objects.
	 * @param Current World that supplies the initial scope for new objects.
	 * @param Error Receives a failed creation or closure diagnostic.
	 * @return True when every admitted Mod can enter registration.
	 */
	bool InstantiateExtensions(UWorld& Current, FString& Error);
	/** @brief Advances the closing-callback boundary before invoking each Mod.
	 * @param Current World bound for the registration callback.
	 * @param Error Receives a rejected registration or closure diagnostic.
	 * @return True when all registrations completed with the World preparing.
	 */
	bool RegisterInstances(UWorld& Current, FString& Error);
	/** @brief Allows service access while each Mod binds its dependencies.
	 * @param Current World bound for the binding callback.
	 * @param Error Receives the diagnostic when a callback closes the World.
	 * @return True if the World remains in preparation after all callbacks.
	 */
	bool BindInstances(UWorld& Current, FString& Error);
	/** @brief Delivers closing callbacks before dropping a Mod's services.
	 * @param Mod Record retained in the plan until its callbacks finish.
	 */
	void CloseMod(FMod& Mod);
	/** @brief Revokes the owner's caller and removes it from the live index.
	 * @param Instance Instance to retire. A null pointer has no effect.
	 */
	void ReleaseOwnerBinding(UObject* Instance);
	/// Releases World-owned resources after all dispatch frames have unwound.
	void Drain();
};
