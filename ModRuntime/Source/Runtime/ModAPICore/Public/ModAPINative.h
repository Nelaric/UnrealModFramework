// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPINative.h
 * @brief Defines checked host access for native callers.
 * @details Part of the ModAPICore module.
 */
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
struct MODAPICORE_API FNativeAccess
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
	/** @brief Makes a generated host API query address available to native Mods.
	 * @param Module Module whose inputs or declarations are being processed.
	 * @param Symbol Symbol name used for lookup in the selected image or archive.
	 * @param Query Query supplied for the current operation.
	 * @tparam T Value type carried or operated on by this template.
	 */
	template <class T> static void RegisterHostQuery(const char* Module, const char* Symbol, T Query)
	{
		StoreHostQuery(UTF8_TO_TCHAR(Module), UTF8_TO_TCHAR(Symbol), reinterpret_cast<void*>(Query));
	}
	/** @brief Finds a published query by module and symbol on the Game Thread.
	 * @param Module Module whose inputs or declarations are being processed.
	 * @param Symbol Symbol name used for lookup in the selected image or archive.
	 * @return Computed result for host query.
	 */
	static void* FindHostQuery(const TCHAR* Module, const TCHAR* Symbol);
	/** @brief Withdraws query addresses when the owning host registration goes
	 * away.
	 * @param Module Module whose inputs or declarations are being processed.
	 * @pre Call on the Game Thread.
	 */
	static void ForgetHostQueries(const TCHAR* Module);
	/** @brief Looks up a context-owned object for a native callback adapter.
	 * @param Context Context supplied for the current operation.
	 * @param Object Object supplied for the current operation.
	 * @return Result containing the object binding or an API error.
	 */
	static TModResult<FObjectBinding> ResolveAnyObject(uint64 Context, uint64 Object);
	/** @brief Checks whether the given context was issued to this host caller.
	 * @param Context Context supplied for the current operation.
	 * @param Caller Caller supplied for the current operation.
	 * @return True when the context condition holds.
	 */
	static bool OwnsContext(uint64 Context, const FCaller& Caller);
	/** @brief Recovers the path of a live SDK reference owned by the calling
	 * context.
	 * @param Context Context supplied for the current operation.
	 * @param Object Object supplied for the current operation.
	 * @param bWritable Whether to apply the writable behavior.
	 * @param OutPath Destination for the path.
	 * @return True on success, or false when the operation cannot complete.
	 */
	static bool ReadSDKObjectPath(uint64 Context, uint64 Object, bool bWritable, FString& OutPath);
	/** @brief Checks whether a live binding identifies this exact source object.
	 * @param Context Context supplied for the current operation.
	 * @param Object Object supplied for the current operation.
	 * @param Source Source supplied for the current operation.
	 * @return True when the object condition holds.
	 */
	static bool MatchesObject(uint64 Context, uint64 Object, const UObject& Source);
	/** @brief Borrows the underlying object only through a live callback binding.
	 * @param Binding Binding supplied for the current operation.
	 * @return Result containing the object or an API error.
	 */
	static TModResult<const UObject*> ReadPayloadObject(const FObjectBinding& Binding);

	/// Resolves the caller context for each input object token.
	using FResolveContext = TFunctionRef<uint64(uint64)>;

	/** @brief Invokes an exported operation synchronously on the game thread.
	 * @param Context Host-issued caller context that owns the target token.
	 * @param Object Nonzero token for the receiving object.
	 * @param Id Exact published operation ID.
	 * @param Signature Generated signature required for this operation.
	 * @param Input Borrowed serialized arguments in declaration order.
	 * @param ContextFor Maps this receiver's argument tokens to their contexts.
	 * @param Out Receives the encoded result on success. Empty on failure.
	 * @validation Checks the binding, scope and permission of object arguments
	 * and delegates argument decoding to the typed adapter.
	 * @return None on success or the binding, projection or invocation error.
	 */
	static EError InvokeProjected(uint64 Context, uint64 Object, const FString& Id, const FString& Signature,
	                              TConstArrayView<uint8> Input, FResolveContext ContextFor, TArray<uint8>& Out);
	/** @brief Resolves an alias eligible for a strong lease.
	 * @param Context Context that issued the alias.
	 * @param Object Token to resolve within that context.
	 * @pre The caller enforces its retention policy.
	 * @return A non-owning pointer or null for an expired or borrowed binding.
	 */
	static UObject* RetainableObject(uint64 Context, uint64 Object);

private:
	/** @brief Stores an exported query address under its module and symbol.
	 * @param Module Module whose inputs or declarations are being processed.
	 * @param Symbol Symbol name used for lookup in the selected image or archive.
	 * @param Query Query supplied for the current operation.
	 * @pre Call on the Game Thread.
	 */
	static void StoreHostQuery(const TCHAR* Module, const TCHAR* Symbol, void* Query);
};
} // namespace Mod::API
