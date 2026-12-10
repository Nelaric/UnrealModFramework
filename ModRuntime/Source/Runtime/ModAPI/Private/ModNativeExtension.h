// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "ModNativeLibrary.h"
#include "ModAPINative.h"
#include "ModExtension.h"
#include "ModInstance.h"
#include "UObject/StrongObjectPtr.h"

#include "ModNativeExtension.generated.h"

struct FModExtensionWorld;
namespace Mod::Loader
{
struct FMountedPackage;
}

UCLASS(MinimalAPI, Transient)
class UModNativeExtensionInstance final : public UModInstance
{
	GENERATED_BODY()
};

namespace Mod::Extension
{
class FNativeGameInstance final
{
public:
	~FNativeGameInstance();
	bool Open(const Mod::Loader::FMountedPackage& Package, FString& Error);

private:
	friend class FNativeExtension;
	static uint32_t UMF_EXTENSION_CALL Log(uint64_t Session, UMF_NativeString Message);
	Mod::Loader::FNativeLibrary Library;
	Mod::Loader::FNativeEntries Entries;
	UMF_GameInstanceSessionV1 Session{};
	uint64 SessionId = 0;
};

class FNativeExtension final : public TSharedFromThis<FNativeExtension>
{
public:
	~FNativeExtension();
	bool Open(const Mod::Loader::FMountedPackage& Package, TSharedRef<FNativeGameInstance> InImage,
	          UModNativeExtensionInstance& Instance, TSharedRef<FModExtensionWorld> World, FString& Error);
	bool Notify(UMF_NativeLifecycle Phase, FString& Error);
	uint32 Reflect(const UMF_NativeReflectionRequestV2& Request, UMF_NativeReflectionReplyV2& Reply) const;
	void Close();

private:
	struct FCallback;
	uint32 Add(const UMF_ExtensionRegistrationV1& Registration, uint64& Token,
	           const UMF_ExtensionRegistrationV2* SDK = nullptr, const char* SourceTypeId = nullptr);
	uint32 Remove(uint64 Token);
	static uint32_t UMF_EXTENSION_CALL Register(uint64_t Session, const UMF_ExtensionRegistrationV1* Registration,
	                                            uint64_t* Token);
	static uint32_t UMF_EXTENSION_CALL RegisterSDK(uint64_t Session, const UMF_ExtensionRegistrationV2* Registration,
	                                               uint64_t* Token);
	static uint32_t UMF_EXTENSION_CALL Unregister(uint64_t Session, uint64_t Token);
	static uint32_t UMF_EXTENSION_CALL Next(uint64_t Token, const void* Input, uint32_t Size, void* Output,
	                                        uint32_t* Committed);
	static void* UMF_EXTENSION_CALL FindHostQuery(const char* Module, const char* Symbol);
	static uint32_t UMF_EXTENSION_CALL Log(uint64_t Session, UMF_NativeString Message);
	static uint32_t UMF_EXTENSION_CALL ResolveObject(uint64_t Session, uint32_t Operation, UMF_NativeString Alias,
	                                                 UMF_NativeString Type, UMF_NativeObjectHandle* Out);
	static uint32_t UMF_EXTENSION_CALL Reference(uint64_t Session, uint32_t Operation, UMF_NativeObjectHandle Object);
	static uint32_t UMF_EXTENSION_CALL ObjectPath(uint64_t Session, UMF_NativeObjectHandle Object, uint32_t Writable,
	                                              char* Buffer, uint32_t Capacity, uint32_t* OutSize);
	uint32 ResolveObjectAlias(uint32 Operation, FName Alias, FName Type, UMF_NativeObjectHandle& Out);
	uint32 ManageReference(uint32 Operation, UMF_NativeObjectHandle Object);
	bool OwnsContext(uint64 Context) const;

	struct FObjectLease
	{
		TStrongObjectPtr<UObject> Object;
		uint32 Count = 0;
	};
	struct FPlayerProvider
	{
		Mod::API::FCaller Caller;
		Mod::API::FNativeContext Context;
	};
	TWeakPtr<FModExtensionWorld> World;
	TWeakObjectPtr<UModNativeExtensionInstance> Owner;
	TMap<uint64, FSubscription> Tokens;
	UMF_ExtensionSessionV1 Shutdown{};
	UMF_NativeNotifyV2 Lifecycle = nullptr;
	UMF_NativeReflectV2 Reflection = nullptr;
	Mod::API::FNativeContext PersistentContext;
	TSet<uint64> RetainableObjects;
	TMap<uint64, FObjectLease> ObjectLeases;
	TMap<FName, FPlayerProvider> PlayerProviders;
	uint64 SessionId = 0;
	uint32 ABIVersion = 0;
	TSharedPtr<FNativeGameInstance> Image;
};
} // namespace Mod::Extension
