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
	/** @brief Attach a World-local object table to an activated receiver.
	 * @param InWorld Borrowed World state retained through a weak reference.
	 * @param InOwner Receiver's registration owner, also held weakly.
	 */
	FModObjectAccess(FModExtensionWorld& InWorld, UObject& InOwner);
	/// Revoke aliases, retained objects and player tokens before deactivation.
	void Close();
	/** @brief Resolve a fixed SDK service or published game operation.
	 * @param Frame Active receiver frame supplying the default context and
	 * target.
	 * @param Call Borrowed request with stage, signature and encoded arguments.
	 * @param Reply Receives the operation result with no output on failure.
	 * @param Error Rejection reason for the requested game operation.
	 * @return True if the request was authorized and completed.
	 */
	bool Invoke(FModCallFrame& Frame, const Env::FCall& Call, Env::FReply& Reply, FString& Error);
	/** @brief Revoke a Blueprint registration on the exact bound behavior.
	 * @param Token Original channel identity, generation and serial.
	 * @param Target Behavior that supplied the delegate.
	 * @return True if the matching registration was removed.
	 */
	bool UnbindEvent(const FSubscription& Token, const UObject& Target);
	/** @brief Detect receipt replacement or retirement during nested dispatch.
	 * @param Subscription Host receipt pinned by the event delivery.
	 * @return True if the live target's registration still holds this exact
	 * receipt.
	 */
	bool OwnsSubscription(const Env::FEventSubscription& Subscription) const;

private:
	friend struct ::FModExtensionWorld;
	friend struct FEnvironmentCallback;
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
	/** @brief Select the receiver's lookup key for a registration.
	 * @param Token Host channel and serial for a Blueprint delegate.
	 * @param DelegateId Guest identifier for WASM, zero for Blueprint.
	 * @return Guest identifier with an empty name or the Blueprint channel and
	 * host serial.
	 */
	static FEventKey EventKey(const FSubscription& Token, uint32 DelegateId);
	/** @brief Match the full host token even when a guest recycles an
	 * identifier.
	 * @param Token Original channel registration with its generation and
	 * serial.
	 * @param DelegateId Guest identifier for WASM, zero for Blueprint.
	 * @return Borrowed entry until the table changes, or null on mismatch.
	 */
	const FRegisteredEvent* FindEvent(const FSubscription& Token, uint32 DelegateId) const;
	/** @brief Discard a channel edit without erasing a replacement registration.
	 * @param Token Exact host token issued for the discarded edit.
	 * @param DelegateId Guest identifier for WASM, zero for Blueprint.
	 */
	void ForgetEvent(const FSubscription& Token, uint32 DelegateId);

	/** @brief Locate a token in the active frame or this receiver's live
	 * contexts.
	 * @param Frame Current frame supplying temporary projection bindings.
	 * @param Token Object handle to look up without consulting suspended
	 * frames.
	 * @return Owning frame, World or player context identifier, or zero if
	 * inaccessible.
	 */
	uint64 FindContext(const FModCallFrame& Frame, uint64 Token) const;
	/** @brief Bind a game-approved alias under the current World policy.
	 * @param Operation SDK request to find a player or object, load a class or
	 * create an object.
	 * @param Alias Name authorized by the game for this receiver.
	 * @param Type Published type required by the request.
	 * @param Object Bound token on success, zero for class loads or failure.
	 * @return None on success or the error from policy, lookup or binding.
	 */
	API::EError ResolveAlias(const FString& Operation, FName Alias, FName Type, uint64& Object);
	/** @brief Adjust the strong reference count for an explicitly retainable
	 * alias.
	 * @param Operation SDK request to retain or release a reference.
	 * @param Context Receiver's persistent World context identifier.
	 * @param Object Retainable handle issued in that context.
	 * @return None on success, PermissionDenied for an unauthorized handle,
	 * BindingExpired for a stale target or missing lease, or Conflict at a
	 * capacity limit.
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
