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
/** @brief Provides native extension support for the generated API and
 * extension runtime.
 */
class FNativeExtension final : public TSharedFromThis<FNativeExtension>
{
public:
	/// Releases resources owned by the native extension.
	~FNativeExtension();
	/** @brief Opens the package used by the native extension.
	 * @param Package Package supplied for the current operation.
	 * @param Instance Instance supplied for the current operation.
	 * @param World World whose extension or API state is being accessed.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return Whether the native extension accepted the requested operation.
	 */
	bool Open(const Mod::Loader::FMountedPackage& Package, UModNativeExtensionInstance& Instance,
	          TSharedRef<FModExtensionWorld> World, FString& Error);
	/** @brief Returns the notify associated with the native extension.
	 * @param Phase Phase supplied for the current operation.
	 * @param Error Receives diagnostic information if the operation fails.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool Notify(UMF_NativeLifecycle Phase, FString& Error);
	/** @brief Returns the reflect associated with the native extension.
	 * @param Request Inputs already selected for this operation.
	 * @param Reply Reply supplied for the current operation.
	 * @return Reflect value produced by the operation.
	 */
	uint32 Reflect(const UMF_NativeReflectionRequestV2& Request, UMF_NativeReflectionReplyV2& Reply) const;
	/// Releases the native extension for the generated API and extension runtime.
	void Close();

private:
	struct FCallback;
	/** @brief Adds the registration in the native extension.
	 * @param Registration Registration supplied for the current operation.
	 * @param Token Token supplied for the current operation.
	 * @param SDK SDK supplied for the current operation.
	 * @param SourceTypeId Identifier used to select the source type.
	 * @return Add value produced by the operation.
	 */
	uint32 Add(const UMF_ExtensionRegistrationV1& Registration, uint64& Token,
	           const UMF_ExtensionRegistrationV2* SDK = nullptr, const char* SourceTypeId = nullptr);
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
	static uint32_t UMF_EXTENSION_CALL Register(uint64_t Session, const UMF_ExtensionRegistrationV1* Registration,
	                                            uint64_t* Token);
	/** @brief Registers the SDK in the native extension.
	 * @param Session Session token identifying the caller's current scope.
	 * @param Registration Registration supplied for the current operation.
	 * @param Token Token supplied for the current operation.
	 * @return Uint 32 t UMF extension call result for register SDK.
	 */
	static uint32_t UMF_EXTENSION_CALL RegisterSDK(uint64_t Session, const UMF_ExtensionRegistrationV2* Registration,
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
	/** @brief Resolves the object alias for the native extension.
	 * @param Operation Operation requested for this call or registration.
	 * @param Alias Alias supplied for the current operation.
	 * @param Type Text supplied to the native extension.
	 * @param Out Destination for the UMF native object handle.
	 * @return Object alias value produced by the operation.
	 */
	uint32 ResolveObjectAlias(uint32 Operation, FName Alias, FName Type, UMF_NativeObjectHandle& Out);
	/** @brief Returns the manage reference associated with the native extension.
	 * @param Operation Operation requested for this call or registration.
	 * @param Object Object supplied for the current operation.
	 * @return Manage reference value produced by the operation.
	 */
	uint32 ManageReference(uint32 Operation, UMF_NativeObjectHandle Object);
	/** @brief Reports whether the native extension owns context.
	 * @param Context Context supplied for the current operation.
	 * @return True when the context condition holds.
	 */
	bool OwnsContext(uint64 Context) const;

	/// Provides object lease support for the generated API and extension runtime.
	struct FObjectLease
	{
		/// Keeps the object alive while the object lease owns this record.
		TStrongObjectPtr<UObject> Object;
		/// Number of count entries tracked by the object lease.
		uint32 Count = 0;
	};
	/** @brief Provides player provider support for the generated API and extension
	 * runtime.
	 */
	struct FPlayerProvider
	{
		/// Records the caller selected for the player provider.
		Mod::API::FCaller Caller;
		/// Records the context selected for the player provider.
		Mod::API::FNativeContext Context;
	};
	/// World whose extension or API state is being accessed.
	TWeakPtr<FModExtensionWorld> World;
	/// Weak Unreal object reference for the owner in the native extension.
	TWeakObjectPtr<UModNativeExtensionInstance> Owner;
	/// Lookup table for tokens maintained by the native extension.
	TMap<uint64, FSubscription> Tokens;
	/// Records the shutdown selected for the native extension.
	UMF_ExtensionSessionV1 Shutdown{};
	/// Records the lifecycle selected for the native extension.
	UMF_NativeNotifyV2 Lifecycle = nullptr;
	/// Records the reflection selected for the native extension.
	UMF_NativeReflectV2 Reflection = nullptr;
	/// Records the persistent context selected for the native extension.
	Mod::API::FNativeContext PersistentContext;
	/// Collection of retainable objects tracked by the native extension.
	TSet<uint64> RetainableObjects;
	/// Lookup table for object leases maintained by the native extension.
	TMap<uint64, FObjectLease> ObjectLeases;
	/// Lookup table for player providers maintained by the native extension.
	TMap<FName, FPlayerProvider> PlayerProviders;
	/// Identifier used by the native extension to match the session.
	uint64 SessionId = 0;
	/// Records the ABI version selected for the native extension.
	uint32 ABIVersion = 0;
	/// Records the library selected for the native extension.
	Mod::Loader::FNativeLibrary Library;
};
} // namespace Mod::Extension
