// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPINative.h
 * @brief Defines checked host access for native callers.
 * @details Part of the ModAPI module.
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

	/** @brief Reissue a World token for a different, authorized caller in the
	 * same World.
	 * @param From Context that supplied the token.
	 * @param Object Opaque token in From.
	 * @param To Short-lived destination context.
	 * @param TypeId Exact published type from the method signature.
	 * @param Lifetime Expires when the receiving call frame unwinds.
	 * @return A new borrow with the receiver's permissions, or a binding
	 * error.
	 */
	static TModResult<uint64> BorrowForService(uint64 From, uint64 Object, uint64 To, const FString& TypeId,
	                                           TWeakPtr<const uint8> Lifetime);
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

	/// Maps a receiver-owned token to its authorized call context.
	using FContextResolver = TFunctionRef<uint64(uint64)>;

	/** @brief Reserve a distinct token for a host-owned asset view.
	 * @return An opaque identity, or zero outside the game thread or on
	 * exhaustion. This does not grant a callable game object binding.
	 */
	static uint64 AllocateAssetToken();

	/** @brief Synchronously decode a published operation on a host-owned
	 * binding. ContextFor maps only this receiver's input tokens. On failure no
	 * result bytes survive.
	 * @param Context Calling scope that issued the target binding.
	 * @param Object Target token owned by this receiver.
	 * @param Id Published operation identifier.
	 * @param Signature Expected wire signature of the operation.
	 * @param Input Borrowed bytes containing the projected parameters.
	 * @param ContextFor Maps input tokens to the receiver's authorized scopes.
	 * @param Out Receives the encoded result only on success.
	 * @param AssetFor Optional receiver-local resolver for asset arguments.
	 * @return The operation status, including any projection error.
	 */
	static EError InvokeProjected(uint64 Context, uint64 Object, const FString& Id, const FString& Signature,
	                              TConstArrayView<uint8> Input, FContextResolver ContextFor, TArray<uint8>& Out,
	                              TFunction<UObject*(uint64)> AssetFor = {});
	/** @brief Resolve a non-borrowed alias for an authorized strong lease.
	 * Caller checks retain policy.
	 * @param Context Authorized scope that issued the alias.
	 * @param Object Alias token to look up in that scope.
	 * @return The live object, or null if the alias cannot be retained.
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
