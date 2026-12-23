// Copyright (c) 2026 Nelaric Contributors
/** @file ModEnvironmentAssets.h
 * @brief Host asset lifetimes and pending loads for one Mod activation.
 */
#pragma once

#include "ModAssetReference.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"

struct FStreamableHandle;

namespace Mod::Env
{
struct FReply;
}

namespace Mod::Extension
{
struct FModCallFrame;
class FModProgram;

/// Session and receiver scopes own their references independently.
class FModAssetAccess final : public TSharedFromThis<FModAssetAccess>
{
public:
	/// Cancel all outstanding requests before releasing this scope's pins.
	~FModAssetAccess();

	/** @brief Load hard assets on the game thread before callbacks begin.
	 * @param Table Borrowed, remapped asset declarations.
	 * @param Owner Empty for the session or the activated class ID.
	 * @param Error Receives an unavailable or incompatible asset path.
	 * @return False if an owning reference failed to load.
	 */
	bool Activate(const FAssetReferences& Table, const FString& Owner, FString& Error);

	/** @brief Handle a versioned language-independent asset request.
	 * @param Program Environment receiving asynchronous completions.
	 * @param Frame Live owner and optional World.
	 * @param Table Bindings from this Mod only.
	 * @param Bytes Borrowed operation, target and arguments.
	 * @param Reply Receives an eight-byte handle, ticket or status.
	 * @param Error Receives a diagnostic for malformed requests.
	 * @return True on a valid request. Zero denotes an unavailable target.
	 */
	bool Invoke(FModProgram& Program, FModCallFrame& Frame, const FAssetReferences& Table, TConstArrayView<uint8> Bytes,
	            Env::FReply& Reply, FString& Error);

	/** @brief Resolve an argument for an already authorized game operation.
	 * @param Token Identity previously returned to this receiver.
	 * @return Live asset or null for an expired or foreign token.
	 */
	UObject* Find(uint64 Token) const;

	/** @brief Drop outstanding requests when a persistent owner loses a World.
	 * @param WorldId Retiring World identity.
	 * @return Tickets whose guest callbacks must be discarded.
	 */
	TArray<uint64> CancelWorld(uint64 WorldId);

private:
	/// One resident asset can have hard and explicit soft owners.
	struct FView
	{
		/// Unpinned assets may become unavailable at any collection.
		TWeakObjectPtr<UObject> Object;
		/// Holds the target while any lease remains.
		TStrongObjectPtr<UObject> Pin;
		/// Number of explicit successful loads.
		uint32 Leases = 0;
		/// Hard dependencies live until this scope is retired.
		bool bHard = false;
	};

	/// The streamable handle pins the result through completion dispatch.
	struct FPending
	{
		/// Zero for session callbacks without a World.
		uint64 WorldId;
		/// Cancellable engine load.
		TSharedPtr<FStreamableHandle> Handle;
	};

	/** @brief Return a receiver-local view after checking type and path.
	 * @param Ref Asset declaration in the current package.
	 * @param Object Resolved object, possibly null.
	 * @param bRetain Keep a hard pin or acquire an explicit lease.
	 * @return A live token or zero if the object did not match.
	 */
	uint64 Publish(const FAssetReference& Ref, UObject* Object, bool bRetain);

	/** @brief Start a request and return control to the script immediately.
	 * @param Program Owner of the requesting instance.
	 * @param Frame Active callback with the original receiver.
	 * @param Ref Exact asset description copied for completion.
	 * @return Cancellable request ticket or zero on failure.
	 */
	uint64 LoadAsync(FModProgram& Program, FModCallFrame& Frame, const FAssetReference& Ref);

	/// Views keyed by unique, non-recycled host tokens.
	TMap<uint64, FView> Views;
	/// One token per live object for this receiver.
	TMap<FObjectKey, uint64> Tokens;
	/// Requests keyed by host tickets.
	TMap<uint64, FPending> Pending;
};
} // namespace Mod::Extension
