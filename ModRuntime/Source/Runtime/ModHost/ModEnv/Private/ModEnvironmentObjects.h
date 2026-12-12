// Copyright (c) 2026 Nelaric Contributors
/** @file ModEnvironmentObjects.h
 * @brief Host-only registration owners and revocable per-instance object access.
 */
#pragma once

#include "ModAPINative.h"
#include "ModEnvironmentHost.h"
#include "ModInstance.h"
#include "ModEnvironmentObjects.generated.h"

/// Inert identity for a WASM receiver in the game's UObject-keyed registration tables.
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
	/// Blueprint target, stable key and optional source filter. WASM uses the receiver.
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

/// One receiver's game-side object table. Never shared across Worlds or packages.
class FModObjectAccess final
{
public:
	/// Attach to an already activated receiver. The World and owner are borrowed.
	FModObjectAccess(FModExtensionWorld& InWorld, UObject& InOwner);
	/// Revoke aliases, retained objects and player tokens before deactivation.
	void Close();
	/// Resolve a fixed SDK service or a published operation. Failure leaves no output.
	bool Invoke(FModCallFrame& Frame, const Env::FCall& Call, Env::FReply& Reply, FString& Error);
	/// Revoke only a matching Blueprint registration on the exact bound behavior.
	bool UnbindEvent(const FSubscription& Token, const UObject& Target);
	/// Check that projection or nested dispatch has not retired or replaced this receipt.
	bool OwnsSubscription(const Env::FEventSubscription& Subscription) const;

private:
	friend struct ::FModExtensionWorld;
	friend struct FEnvironmentCallback;
	/// WASM identifies a guest token. Blueprint identifies a channel and host serial.
	using FEventKey = TPair<FName, uint64>;
	/// The channel serial distinguishes old snapshots when a guest reuses its token.
	struct FRegisteredEvent
	{
		/// Channel identity and issuing World generation.
		FSubscription Token;
		/// Exact target required to cancel a Blueprint delegate.
		TWeakObjectPtr<UObject> Target;
		/// The table owns authority. In-flight calls may pin it until they unwind.
		TSharedPtr<const Env::FEventSubscription> Binding;
	};
	/// Map a host channel registration to the issuing receiver's lookup key.
	static FEventKey EventKey(const FSubscription& Token, uint32 DelegateId);
	/// Match the complete host token even when a guest has recycled its local ID.
	const FRegisteredEvent* FindEvent(const FSubscription& Token, uint32 DelegateId) const;
	/// A discarded channel edit must not remove a replacement using the same guest token.
	void ForgetEvent(const FSubscription& Token, uint32 DelegateId);

	/// Find a token only in the active frame or one of this receiver's live World contexts.
	uint64 FindContext(const FModCallFrame& Frame, uint64 Token) const;
	/// Bind only an alias authorized by the current World policy.
	API::EError ResolveAlias(const FString& Operation, FName Alias, FName Type, uint64& Object);
	/// Apply a reference operation to this player's or receiver's own handle only.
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
