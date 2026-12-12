// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeExtension.h
 * @brief Connects runtime extension dispatch to the native ABI.
 * @details Part of the ModAPI module.
 */
#pragma once

#include "ModNativeLibrary.h"
#include "ModAPINative.h"
#include "ModExtension.h"
#include "ModInstance.h"
#include "UObject/StrongObjectPtr.h"

#include "ModNativeExtension.generated.h"

struct FModExtensionWorld;
/// Owns package preparation, mounting, and native image loading.
namespace Mod::Loader
{
struct FMountedPackage;
}

/** @brief Provides mod native extension instance support for the generated API
 * and extension runtime.
 */
UCLASS(MinimalAPI, Transient)
class UModNativeExtensionInstance final : public UModInstance
{
	GENERATED_BODY()
};

namespace Mod::Extension
{
/// Retains a loaded Mod library and its optional GameInstance session.
class FNativeGameInstance final
{
public:
	/// Closes the GameInstance session while the library is still resident.
	~FNativeGameInstance();
	/** @brief Loads a Mod library and starts its GameInstance entry when present.
	 * @param Package Mounted package whose native library is loaded.
	 * @param Error Receives the failure diagnostic.
	 * @pre Call on the Game Thread.
	 * @return True when the v0 game-instance session opens.
	 */
	bool Open(const Mod::Loader::FMountedPackage& Package, FString& Error);

private:
	friend class FNativeExtension;
	/** @brief Logs a message on behalf of a live GameInstance session.
	 * @param Session Token identifying the native session.
	 * @param Message Borrowed UTF-8 message.
	 * @return Native status for the log request.
	 */
	static uint32_t UMF_EXTENSION_CALL Log(uint64_t Session, UMF_NativeString Message);
	/// Keeps the native entries resident through session teardown.
	Mod::Loader::FNativeLibrary Library;
	/// Stores the callbacks returned by the GameInstance entry.
	UMF_GameInstanceSessionV0 Session{};
	/// Identifies the native GameInstance to host callbacks.
	uint64 SessionId = 0;
};

/// Owns a native extension session and its bindings for one World.
class FNativeExtension final : public TSharedFromThis<FNativeExtension>
{
public:
	/// Closes the World session before releasing the native image.
	~FNativeExtension();
	/** @brief Opens a World session in the native Mod library.
	 * @param Package Mounted package identifying the extension.
	 * @param InImage Retained native library and GameInstance session.
	 * @param Instance Host instance that owns the session's authorizations.
	 * @param World World state in which the extension registers.
	 * @param Error Receives the startup diagnostic on failure.
	 * @return True when the native entry accepts the World session.
	 */
	bool Open(const Mod::Loader::FMountedPackage& Package, TSharedRef<FNativeGameInstance> InImage,
	          UModNativeExtensionInstance& Instance, TSharedRef<FModExtensionWorld> World, FString& Error);
	/** @brief Notifies the native Mod after this World plan is published.
	 * @param Error Receives the diagnostic when the callback fails.
	 * @return True on success or when the extension has no lifecycle callback.
	 */
	bool NotifyWorldReady(FString& Error);
	/** @brief Returns the reflect associated with the native extension.
	 * @param Request Inputs already selected for this operation.
	 * @param Reply Reply supplied for the current operation.
	 * @return Reflect value produced by the operation.
	 */
	uint32 Reflect(const UMF_NativeReflectionRequestV0& Request, UMF_NativeReflectionReplyV0& Reply) const;
	/// Releases the native extension for the generated API and extension runtime.
	void Close();

private:
	struct FCallback;
	/** @brief Adds the registration in the native extension.
	 * @param Registration Registration supplied for the current operation.
	 * @param Token Token supplied for the current operation.
	 * @return Add value produced by the operation.
	 */
	uint32 Add(const UMF_ExtensionRegistrationV0& Registration, uint64& Token);
	/** @brief Removes the token in the native extension.
	 * @param Token Token supplied for the current operation.
	 * @return Remove value produced by the operation.
	 */
	uint32 Remove(uint64 Token);
	/** @brief Registers the session in the native extension.
	 * @param Session Session token identifying the caller's current scope.
	 * @param Registration Registration supplied for the current operation.
	 * @param Token Token supplied for the current operation.
	 * @return Uint 32 t UMF extension call result for register.
	 */
	static uint32_t UMF_EXTENSION_CALL Register(uint64_t Session, const UMF_ExtensionRegistrationV0* Registration,
	                                            uint64_t* Token);
	/** @brief Unregisters the session in the native extension.
	 * @param Session Session token identifying the caller's current scope.
	 * @param Token Token supplied for the current operation.
	 * @return Uint 32 t UMF extension call result for unregister.
	 */
	static uint32_t UMF_EXTENSION_CALL Unregister(uint64_t Session, uint64_t Token);
	/** @brief Returns the next associated with the native extension.
	 * @param Token Token supplied for the current operation.
	 * @param Input Input supplied for the generated API and extension runtime.
	 * @param Size Size supplied for the current operation.
	 * @param Output Destination for the operation result.
	 * @param Committed Committed supplied for the current operation.
	 * @return Uint 32 t UMF extension call result for next.
	 */
	static uint32_t UMF_EXTENSION_CALL Next(uint64_t Token, const void* Input, uint32_t Size, void* Output,
	                                        uint32_t* Committed);
	/** @brief Looks up the host query used by the native extension.
	 * @param Module Module whose inputs or declarations are being processed.
	 * @param Symbol Symbol name used for lookup in the selected image or archive.
	 * @return Void UMF extension call result for host query.
	 */
	static void* UMF_EXTENSION_CALL FindHostQuery(const char* Module, const char* Symbol);
	/** @brief Returns the log associated with the native extension.
	 * @param Session Session token identifying the caller's current scope.
	 * @param Message Text reported to the caller or diagnostic consumer.
	 * @return Uint 32 t UMF extension call result for log.
	 */
	static uint32_t UMF_EXTENSION_CALL Log(uint64_t Session, UMF_NativeString Message);
	/** @brief Resolves the object for the native extension.
	 * @param Session Session token identifying the caller's current scope.
	 * @param Operation Operation requested for this call or registration.
	 * @param Alias Alias supplied for the current operation.
	 * @param Type UMF native string supplied to the native extension.
	 * @param Out Destination for the UMF native object handle.
	 * @return Uint 32 t UMF extension call result for object.
	 */
	static uint32_t UMF_EXTENSION_CALL ResolveObject(uint64_t Session, uint32_t Operation, UMF_NativeString Alias,
	                                                 UMF_NativeString Type, UMF_NativeObjectHandle* Out);
	/** @brief Returns the reference associated with the native extension.
	 * @param Session Session token identifying the caller's current scope.
	 * @param Operation Operation requested for this call or registration.
	 * @param Object Object supplied for the current operation.
	 * @return Uint 32 t UMF extension call result for reference.
	 */
	static uint32_t UMF_EXTENSION_CALL Reference(uint64_t Session, uint32_t Operation, UMF_NativeObjectHandle Object);
	/** @brief Returns the object path associated with the native extension.
	 * @param Session Session token identifying the caller's current scope.
	 * @param Object Object supplied for the current operation.
	 * @param Writable Writable supplied for the current operation.
	 * @param Buffer Buffer supplied for the current operation.
	 * @param Capacity Capacity supplied for the current operation.
	 * @param OutSize Destination for the size.
	 * @return Uint 32 t UMF extension call result for object path.
	 */
	static uint32_t UMF_EXTENSION_CALL ObjectPath(uint64_t Session, UMF_NativeObjectHandle Object, uint32_t Writable,
	                                              char* Buffer, uint32_t Capacity, uint32_t* OutSize);
	// Both session levels issue identities from the same sequence.
	friend class FNativeGameInstance;
	/// Issues a process-unique token, or zero when the sequence is exhausted.
	static uint64 AllocateToken();
	/** @brief Looks up a live World session on the Game Thread.
	 * @param Session Token issued for the World session.
	 * @return Pinned session, or an empty pointer if it is unavailable.
	 */
	static TSharedPtr<FNativeExtension> FindSession(uint64 Session);
	/** @brief Maps a host API result to its versioned ABI status.
	 * @param Error Host API result to encode.
	 * @return The corresponding ABI status code.
	 */
	static uint32 EncodeStatus(Mod::API::EError Error);
	/// Retires the session's object contexts, player callers and leases.
	void ReleaseObjectAccess();
	/** @brief Resolves an authorized local player alias in the current World.
	 * @param WorldState Admitted plan holding the player rule and grants.
	 * @param Instance Registered owner requesting the binding.
	 * @param Current Live World used to check the player returned by the rule.
	 * @param Alias Host-defined name of the player rule.
	 * @param Type Expected published API type of the provider.
	 * @param Out Receives the native context and scope token on success.
	 * @pre WorldState, Instance and the API registry are live for this frame.
	 * @return Versioned ABI status for the binding and access checks.
	 */
	uint32 FindPlayerProvider(FModExtensionWorld& WorldState, const UModNativeExtensionInstance& Instance,
	                          UWorld& Current, FName Alias, FName Type, UMF_NativeObjectHandle& Out);
	/** @brief Resolves a host-authorized object or player alias.
	 * @param Operation ABI operation validated by the caller.
	 * @param Alias Host-defined alias to look up, load or create.
	 * @param Type Published API type expected by the native caller.
	 * @param Out Receives the context-bound handle on success.
	 * @return ABI status. A callback may expire the World during resolution.
	 */
	uint32 ResolveObjectAlias(uint32 Operation, FName Alias, FName Type, UMF_NativeObjectHandle& Out);
	/** @brief Validates an object handle or adjusts its strong lease.
	 * @param Operation Validate, retain or release from the native ABI.
	 * @param Object Handle whose context identifies the owning caller.
	 * @return ABI status. Retention requires an eligible published token.
	 */
	uint32 ManageReference(uint32 Operation, UMF_NativeObjectHandle Object);
	/** @brief Verifies that a native context belongs to this extension.
	 * @param Context Token issued to the World caller or a player caller.
	 * @return True when the registry still recognizes the context owner.
	 */
	bool OwnsContext(uint64 Context) const;

	/// Pins one Unreal object across native retain and release calls.
	struct FObjectLease
	{
		/// Keeps the UE target alive until the last retain is released.
		TStrongObjectPtr<UObject> Object;
		/// Outstanding retains for one published handle.
		uint32 Count = 0;
	};
	/// Owns the caller and context for one authorized player alias.
	struct FPlayerProvider
	{
		/// Revocable caller restricted to the resolved local player's scope.
		Mod::API::FCaller Caller;
		/// Context exposes the provider scope token to this native session.
		Mod::API::FNativeContext Context;
	};
	/// World whose extension or API state is being accessed.
	TWeakPtr<FModExtensionWorld> World;
	/// Host instance whose package grants govern callbacks and object queries.
	TWeakObjectPtr<UModNativeExtensionInstance> Owner;
	/// Native registration tokens mapped to World subscriptions.
	TMap<uint64, FSubscription> Tokens;
	/// Callbacks returned when the native World session opens.
	UMF_ExtensionSessionV0 Session{};
	/// Lazily opened context for object aliases, owned through World close.
	Mod::API::FNativeContext PersistentContext;
	/// Tokens issued by rules that permit the SDK to retain targets.
	TSet<uint64> RetainableObjects;
	/// Host references held on behalf of the SDK, keyed by object token.
	TMap<uint64, FObjectLease> ObjectLeases;
	/// Per-alias player contexts kept through World close.
	TMap<FName, FPlayerProvider> PlayerProviders;
	/// World registration token. Zero means there is no session to close.
	uint64 SessionId = 0;
	/// Keeps the library and GameInstance alive through World teardown.
	TSharedPtr<FNativeGameInstance> Image;
};
} // namespace Mod::Extension
