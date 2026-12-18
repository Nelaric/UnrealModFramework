// Copyright (c) 2026 Nelaric Contributors
/** @file ModEnvironmentObjects.h
 * @brief Host-only registration owners and revocable per-instance object
 * access.
 */
#pragma once

#include "ModAPINative.h"
#include "ModEnvironmentHost.h"
#include "ModInstance.h"
#include "ModEnvironmentObjects.generated.h"

/** @brief Inert identity for a WASM receiver in the game's UObject-keyed
 * registration tables.
 */
UCLASS(Transient, NotBlueprintable)
class UModEnvironmentOwner final : public UModInstance
{
	GENERATED_BODY()
};

namespace Mod::Extension
{
/// Synchronous inputs and registration result for one manual event.
struct FModEventRequest
{
	/** @brief Blueprint target, stable key and optional source filter. WASM uses
	 * the receiver.
	 */
	FHandler Handler;
	/// Narrower published source selected by the Blueprint SDK, if any.
	FName SourceType;
	/// Signature obtained when installing the inherited source filter.
	FString SourceSignature;
	/// An explicitly bound behavior keeps the rights of its original object view.
	uint64 BoundContext = 0;
	uint64 BoundObject = 0;
	/// Only Blueprint supplies a delegate. The executor provides its owner frame.
	TFunction<bool()> Deliver;
	/// Nonzero WASM token and the projection width expected by that guest.
	uint32 DelegateId = 0;
	uint32 Width = 0;
	/// Set only after both the channel and the receiver accept the binding.
	FSubscription Token;
	/// Host-only receipt for the WASM executor.
	TWeakPtr<const Env::FEventSubscription> Receipt;
	/// Preserves the channel's rejection for Blueprint callers.
	API::EError Status = API::EError::BindingExpired;
};

/** @brief One receiver's game-side object table. Never shared across Worlds
 * or packages.
 */
class FModObjectAccess final
{
public:
	/** @brief Attach to an already activated receiver. The World and owner are
	 * borrowed.
	 * @param InWorld World that owns the receiver's access policy.
	 * @param InOwner Activated receiver whose object tokens are being tracked.
	 */
	FModObjectAccess(FModExtensionWorld& InWorld, UObject& InOwner);
	/// Revoke aliases, retained objects and player tokens before deactivation.
	void Close();
	/** @brief Resolve a fixed SDK service or a published operation. Failure
	 * leaves no output.
	 * @param Frame Active execution frame used to authorize object access.
	 * @param Call SDK service or published operation with projected input.
	 * @param Reply Receives the projected result when the request succeeds.
	 * @param Error Receives a diagnostic if the operation fails.
	 * @return True if the operation completed for this receiver.
	 */
	bool Invoke(FModCallFrame& Frame, const Env::FCall& Call, Env::FReply& Reply, FString& Error);
	/** @brief Revoke only a matching Blueprint registration on the exact bound
	 * behavior.
	 * @param Token Registration issued when the delegate was bound.
	 * @param Target Behavior object that must own the delegate.
	 * @return True if the matching delegate was unbound.
	 */
	bool UnbindEvent(const FSubscription& Token, const UObject& Target);
	/** @brief Check that projection or nested dispatch has not retired or
	 * replaced this receipt.
	 * @param Subscription Registration captured before invoking user code.
	 * @return True only for a registration still owned by this receiver.
	 */
	bool OwnsSubscription(const Env::FEventSubscription& Subscription) const;

private:
	friend struct ::FModExtensionWorld;
	friend struct FEnvironmentCallback;
	friend class FServiceDirectory;
	/** @brief WASM identifies a guest token. Blueprint identifies a channel and
	 * host serial.
	 */
	using FEventKey = TPair<FName, uint64>;
	/** @brief The channel serial distinguishes old snapshots when a guest reuses
	 * its token.
	 */
	struct FRegisteredEvent
	{
		/// Channel identity and issuing World generation.
		FSubscription Token;
		/// Exact target required to cancel a Blueprint delegate.
		TWeakObjectPtr<UObject> Target;
		/// The table owns authority. In-flight calls may pin it until they unwind.
		TSharedPtr<const Env::FEventSubscription> Binding;
	};
	/** @brief Map a host channel registration to the issuing receiver's lookup
	 * key.
	 * @param Token Host channel registration with its World generation.
	 * @param DelegateId Receiver-local identifier of the bound delegate.
	 * @return The lookup key for this registration and delegate.
	 */
	static FEventKey EventKey(const FSubscription& Token, uint32 DelegateId);
	/** @brief Match the complete host token even when a guest has recycled its
	 * local ID.
	 * @param Token Exact registration that must still be active.
	 * @param DelegateId Receiver-local identifier of the requested delegate.
	 * @return The matching event record, or null for a stale registration.
	 */
	const FRegisteredEvent* FindEvent(const FSubscription& Token, uint32 DelegateId) const;
	/** @brief A discarded channel edit must not remove a replacement using the
	 * same guest token.
	 * @param Token Retired registration whose record should be discarded.
	 * @param DelegateId Local delegate identifier used by that registration.
	 */
	void ForgetEvent(const FSubscription& Token, uint32 DelegateId);

	/** @brief Find a token only in the active frame or one of this receiver's
	 * live World contexts.
	 * @param Frame Live call frame that may have issued a borrowed token.
	 * @param Token Object token to resolve within this receiver.
	 * @return The issuing context identifier, or zero if inaccessible.
	 */
	uint64 FindContext(const FModCallFrame& Frame, uint64 Token) const;
	/** @brief Bind only an alias authorized by the current World policy.
	 * @param Operation Requested alias lookup operation.
	 * @param Alias Published name of the game object.
	 * @param Type SDK type required for the alias.
	 * @param Object Receives the authorized object token on success.
	 * @return The result of applying the alias policy and binding the object.
	 */
	API::EError ResolveAlias(const FString& Operation, FName Alias, FName Type, uint64& Object);
	/** @brief Apply a reference operation to this player's or receiver's own
	 * handle only.
	 * @param Operation Reference acquisition or release requested by the SDK.
	 * @param Context Persistent context that owns the reference.
	 * @param Object Token of the retainable alias.
	 * @return The status of the requested change to the strong lease.
	 */
	API::EError Reference(const FString& Operation, uint64 Context, uint64 Object);

	/// Strong references are permitted only for explicitly retainable aliases.
	struct FObjectLease
	{
		/// Retained until the last release or scope shutdown.
		TStrongObjectPtr<UObject> Object;
		/// Outstanding retain operations within this scope.
		uint32 Count = 0;
	};
	/// Game-owned context revoked on controller replacement.
	struct FPlayerProvider
	{
		/// Caller carrying the current package grant restriction.
		API::FCaller Caller;
		/// Opaque player scope and context tokens.
		API::FNativeContext Context;
		/// Bound player object. The scope token never leaves the game.
		uint64 Object = 0;
	};
	/// Weak references avoid cycles through the dispatch snapshots.
	TWeakPtr<FModExtensionWorld> World;
	/// Game owner of this implementation.
	TWeakObjectPtr<UObject> Owner;
	/// Non-borrowed aliases bound for this World only.
	API::FNativeContext PersistentContext;
	/// Explicitly retainable handles issued by the host.
	TSet<uint64> RetainableObjects;
	/// Bounded live references.
	TMap<uint64, FObjectLease> ObjectLeases;
	/// World-local authority, revoked on cancellation, channel discard or Close.
	TMap<FEventKey, FRegisteredEvent> Subscriptions;
	/// Player contexts keyed by a host-approved alias.
	TMap<FName, FPlayerProvider> PlayerProviders;
};
} // namespace Mod::Extension
