// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPINative.h */
#pragma once

#include "ModAPIRegistry.h"

namespace Mod::API
{
/// Process-local tokens issued by the host for an authorized caller.
struct FNativeContext
{
	/// Calling identity; zero is never a valid context.
	uint64 Context = 0;
	/// Context-owned scope token, zero when provider access is disabled.
	uint64 Scope = 0;
};

/** @brief Native token access for generated C ABI bridges.
 * @par Threading
 * Issue and resolve context and object tokens on the Game Thread.
 *
 * @par Lifetime
 * A context expires with its host-issued caller or registry. Close
 * the context to retire its tokens early.
 */
struct MODAPI_API FNativeAccess
{
	/** @brief Issues opaque tokens for a host-approved caller.
	 * @param Registry The caller's registry.
	 * @param Caller The host-issued caller and permission grant.
	 * @param bExposeScope Whether scope-provider access is available.
	 * @return Tokens or a thread/lifetime failure.
	 */
	static TModResult<FNativeContext> Open(FRegistry& Registry, const FCaller& Caller, bool bExposeScope = true);
	/** @brief Releases a native context and every object token it owns.
	 * @param Context A token issued by Open.
	 * @return Success or a thread/lifetime failure.
	 */
	static TModResult<void> Close(uint64 Context);
	/** @brief Resolves a scope/provider or object token for a generated call.
	 * @param Context The calling identity.
	 * @param Target The caller's scope or an object issued to this context.
	 * @param TypeId The exact generated source type.
	 * @param Signature The expected generated calling-table signature.
	 * @return A checked binding without exposing a raw object address.
	 */
	static TModResult<FObjectBinding> Resolve(uint64 Context, uint64 Target, FName TypeId, const TCHAR* Signature);
	/** @brief Resolves an object token on the game thread.
	 * @param Context The calling identity.
	 * @param Target An object token issued to this context.
	 * @param TypeId The exact generated source type.
	 * @param Signature The expected generated calling-table signature.
	 * @return The checked object binding or an authorization error.
	 */
	static TModResult<FObjectBinding> ResolveObject(uint64 Context, uint64 Target, FName TypeId,
	                                                const TCHAR* Signature);
	/** @brief Publishes an authorized object as a context-owned token.
	 * @param Context The identity receiving the result.
	 * @param Binding The generated and validated object projection.
	 * @return A nonzero token or a lifetime/scope failure.
	 * @details A matching live binding may reuse an existing token in this
	 * context. Borrowed object tokens follow the binding's lifetime.
	 */
	static TModResult<uint64> Publish(uint64 Context, FObjectBinding Binding);
	/** @brief Releases an object token without affecting the actual UObject.
	 * @param Context The identity owning the token.
	 * @param Object The object token to release.
	 * @return Success or a thread/lifetime failure.
	 */
	static TModResult<void> Release(uint64 Context, uint64 Object);

public:
	/// Makes a generated host API query address available to native Mods.
	template <class T> static void RegisterHostQuery(const char* Module, const char* Symbol, T Query)
	{
		StoreHostQuery(UTF8_TO_TCHAR(Module), UTF8_TO_TCHAR(Symbol), reinterpret_cast<void*>(Query));
	}
	/// Finds a published query by module and symbol on the Game Thread.
	static void* FindHostQuery(const TCHAR* Module, const TCHAR* Symbol);
	/// Withdraws query addresses when the owning host registration goes away.
	static void ForgetHostQueries(const TCHAR* Module);
	/// Looks up a context-owned object for a native callback adapter.
	static TModResult<FObjectBinding> ResolveAnyObject(uint64 Context, uint64 Object);
	/// Checks whether the given context was issued to this host caller.
	static bool OwnsContext(uint64 Context, const FCaller& Caller);
	/// Recovers the path of a live SDK reference owned by the calling context.
	static bool ReadSDKObjectPath(uint64 Context, uint64 Object, bool bWritable, FString& OutPath);
	/// Checks whether a live binding identifies this exact source object.
	static bool MatchesObject(uint64 Context, uint64 Object, const UObject& Source);
	/// Borrows the underlying object only through a live callback binding.
	static TModResult<const UObject*> ReadPayloadObject(const FObjectBinding& Binding);

private:
	static void StoreHostQuery(const TCHAR* Module, const TCHAR* Symbol, void* Query);
};
} // namespace Mod::API
