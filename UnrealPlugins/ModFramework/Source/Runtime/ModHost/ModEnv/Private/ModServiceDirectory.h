// Copyright (c) 2026 Nelaric Contributors
/** @file ModServiceDirectory.h
 * @brief Registration, authorized cross-runtime delivery and deferred
 * results for one game session.
 */
#pragma once

#include "Containers/Ticker.h"
#include "ModEnvironmentHost.h"

struct FModExtensionSession;

namespace Mod::Extension
{
/** @brief Read published and imported methods against the game's live
 * table.
 * @param Package Owning archive, still pinned by the host.
 * @param Registry Compiled game definitions.
 * @param Classes Attach offers to their exact implementing class, or leave
 * empty at preflight.
 * @param Error Receives a diagnostic on failure.
 * @return False for an inconsistent implementation, identity, signature or
 * scope.
 */
bool ReadServiceContracts(const Loader::FMountedPackage& Package, const API::FRegistry& Registry,
                          TArrayView<Env::FClassDesc> Classes, FString& Error);

/** @brief Game Thread directory. Session scope uses World ID zero. Only
 * sealed deliveries reach backends.
 */
class FServiceDirectory
{
public:
	/** @brief Allocate a Game Thread identity shared by both provider kinds.
	 * @return A new identity, or zero if the process exhausted its IDs.
	 */
	static Env::FServiceHandle NewHandle();

	/** @brief Install a weak game-thread ticker independent of map changes.
	 * @param Session Owning session with prepared and activated persistent
	 * instances.
	 * @param Error Receives a registration or dependency error.
	 * @return True once all session providers and consumers have been
	 * resolved.
	 */
	bool Start(FModExtensionSession& Session, FString& Error);
	/** @brief Close pending deliveries and detach the ticker before destroying
	 * any persistent instances.
	 */
	~FServiceDirectory();

	/** @brief Collect all offers before World registration callbacks run.
	 * @param World New World, with all receivers instantiated.
	 * @param Error Receives a diagnostic on conflict.
	 * @return Whether all implementation classes were present exactly once.
	 */
	bool RegisterWorld(FModExtensionWorld& World, FString& Error);
	/** @brief Remove only the specified World's bindings and retire its
	 * outstanding tickets.
	 * @param WorldId Nonzero scope being drained.
	 */
	void CloseWorld(uint64 WorldId);
	/** @brief Look up a registered executor-backed service.
	 * @param Need Consumer's dependency declaration.
	 * @param Consumer Canonical GUID of the package asking for access.
	 * @param WorldId Current World or zero for session-only lookup.
	 * @return True for a live provider with an exact matching, permitted binding.
	 */
	bool Available(const Loader::FServiceDependency& Need, const FString& Consumer, uint64 WorldId) const;
	/** @brief Execute a service command from a currently authorized host call.
	 * @param Package Pinned caller package.
	 * @param Frame Innermost frame of the calling program.
	 * @param Call Incoming method request or completion.
	 * @param Reply Synchronous output or an asynchronous ticket on success.
	 * @param Error Receives a failure diagnostic.
	 * @return True on a committed command. Only the host may deliver a result.
	 */
	bool Invoke(const Loader::FMountedPackage& Package, FModCallFrame& Frame, const Env::FCall& Call,
	            Env::FReply& Reply, FString& Error);

private:
	/// Registration holds no extra lease on the session or its World.
	struct FEndpoint
	{
		FString ModId;
		TWeakPtr<FModProgram> Program;
		TWeakObjectPtr<UObject> Owner;
		uint64 Instance = 0;
		TSharedPtr<const Env::FServiceDesc> Interface;
		FName Permission;
		FString Version;
		Env::FServiceHandle Handle = {};
	};

	/** @brief One live request or terminal response. No stack or VM pointer
	 * survives the submitting call.
	 */
	struct FRequest
	{
		FEndpoint Caller;
		FEndpoint Provider;
		TWeakPtr<FModExtensionWorld> World;
		uint64 WorldId = 0;
		FString Method;
		FString Signature;
		TArray<uint8> Bytes;
		bool bFinished = false;
		bool bFailed = false;
	};

	using FKey = TPair<uint64, FName>;
	TWeakPtr<FModExtensionSession> Session;
	FTSTicker::FDelegateHandle Ticker;
	TMap<FKey, FEndpoint> Providers;
	TMap<uint64, FRequest> Pending;
	TArray<uint64> Completed;
	uint64 NextTicket = 0;
	int64 QueuedBytes = 0;

	/** @brief Register class-backed services in one already instantiated scope.
	 * @param Error Receives a diagnostic on failure.
	 * @param Package Pinned archive declaring these services.
	 * @param Program Program that owns the service implementations.
	 * @param Receivers Activated receivers in this scope.
	 * @param WorldId World identity, or zero for GameInstance services.
	 * @return True if all offers were registered in this scope.
	 */
	bool Register(const Loader::FMountedPackage& Package, const TSharedPtr<FModProgram>& Program,
	              TConstArrayView<FModReceiver> Receivers, uint64 WorldId, FString& Error);
	/** @brief Resolve the live per-World receiver, or the session receiver for
	 * a map-independent delivery.
	 * @param Endpoint Registered owner and instance identity.
	 * @param World Delivery World, or null for a session-only call.
	 * @return A borrowed live receiver, or null when retired.
	 */
	static const FModReceiver* Resolve(const FEndpoint& Endpoint, FModExtensionWorld* World);
	/** @brief Reissue an object handle in the receiving synchronous frame and
	 * preserve read-only restrictions.
	 * @param Destination Frame authorized to receive the borrowed object.
	 * @param Source Source frame that owns the current object handle.
	 * @param Token Replaced with a receiver-scoped token on success.
	 * @param Type Declared wire type of the value.
	 * @return True if both frames permit the World-scoped loan.
	 */
	static bool Borrow(FModCallFrame& Source, FModCallFrame& Destination, const FString& Type, uint64& Token);
	/** @brief Invoke an existing game-backed provider under the requesting
	 * receiver's ModAPI caller.
	 * @param Call Borrowed request and its operation signature.
	 * @param Error Receives a diagnostic on failure.
	 * @param Frame Authenticated caller frame.
	 * @param Need Verified consumer dependency.
	 * @param Reply Receives the projected response on success.
	 * @return True if the game binding accepted the operation.
	 */
	static bool InvokeObject(const Loader::FServiceDependency& Need, FModCallFrame& Frame, const Env::FCall& Call,
	                         Env::FReply& Reply, FString& Error);
	/** @brief Verify completion ownership and queue the first terminal result.
	 * @param Call Borrowed request and its operation signature.
	 * @param Error Receives a diagnostic on failure.
	 * @param Frame Authenticated caller frame.
	 * @return True if the request accepted its first terminal outcome.
	 */
	bool Complete(const FModCallFrame& Frame, const Env::FCall& Call, FString& Error);
	/** @brief Commit copied data only after authenticating the caller or the
	 * provider's completion capability.
	 * @param Bytes Copied result bytes, empty on failure.
	 * @param Error Receives a diagnostic on failure.
	 * @param Ticket Session-local request identity.
	 * @param bFailed True for a failed or cancelled request.
	 * @return True if the result was validated and queued.
	 */
	bool Finish(uint64 Ticket, bool bFailed, TConstArrayView<uint8> Bytes, FString& Error);
	/** @brief Cancel unfinished requests for the selected provider or World.
	 * @param Provider Retire only this provider when supplied.
	 * @param WorldId World identity, or zero for GameInstance services.
	 */
	void Retire(uint64 WorldId, const FEndpoint* Provider);
	/// Deliver a bounded snapshot. Nested work waits for a subsequent tick.
	void Tick();
};
} // namespace Mod::Extension
