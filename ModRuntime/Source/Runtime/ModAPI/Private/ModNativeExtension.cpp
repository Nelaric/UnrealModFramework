// Copyright (c) 2026 Nelaric Contributors
// Owns native GameInstance and World sessions while their libraries stay resident.
#include "ModNativeExtension.h"

#include "Containers/StringConv.h"
#include "Engine/World.h"
#include "ModExtensionWorld.h"

namespace Mod::Extension
{
using API::FNativeAccess;

namespace
{
uint64 LastNativeToken = 0;
TMap<uint64, TWeakPtr<FNativeExtension>> WorldSessions;
TMap<uint64, FString> GameInstanceModIds;

uint32 LogNativeMessage(const FString& ModId, UMF_NativeString Message)
{
	if (!Message.Data || Message.Size > 4096)
	{
		return UMF_ExtensionInvalid;
	}
	const FUTF8ToTCHAR Text(Message.Data, static_cast<int32>(Message.Size));
	UE_LOG(LogTemp, Log, TEXT("[%s] %.*s"), *ModId, Text.Length(), Text.Get());
	return UMF_ExtensionOk;
}

} // namespace

uint64 FNativeExtension::AllocateToken()
{
	return LastNativeToken == MAX_uint64 ? 0 : ++LastNativeToken;
}

TSharedPtr<FNativeExtension> FNativeExtension::FindSession(uint64 Session)
{
	return WorldSessions.FindRef(Session).Pin();
}

uint32 FNativeExtension::EncodeStatus(API::EError Error)
{
	static_assert(static_cast<uint32>(API::EError::QueueFull) == UMF_ExtensionQueueFull);
	return static_cast<uint32>(Error);
}

FNativeGameInstance::~FNativeGameInstance()
{
	if (Session.Close)
	{
#if !PLATFORM_EXCEPTIONS_DISABLED
		try
		{
#endif
			Session.Close(Session.User);
#if !PLATFORM_EXCEPTIONS_DISABLED
		}
		catch (...)
		{
			UE_LOG(LogTemp, Error, TEXT("Native Mod GameInstance shutdown raised an exception."));
		}
#endif
	}
	GameInstanceModIds.Remove(SessionId);
}

bool FNativeGameInstance::Open(const Mod::Loader::FMountedPackage& Package, FString& Error)
{
	check(IsInGameThread());
	const auto Entry = Library.Open(Package, Error);
	if (!Entry)
	{
		return false;
	}
	SessionId = FNativeExtension::AllocateToken();
	if (!SessionId)
	{
		Error = Package.ModId + TEXT(": could not allocate a native GameInstance session.");
		return false;
	}
	GameInstanceModIds.Add(SessionId, Package.ModId);
	static const UMF_GameInstanceHostV0 Host{sizeof(UMF_GameInstanceHostV0), UMF_GAME_INSTANCE_ABI_VERSION, &Log};
	UMF_GameInstanceSessionV0 Reply{sizeof(Reply), UMF_GAME_INSTANCE_ABI_VERSION, 0, nullptr, nullptr};
	uint32 Result = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
	try
	{
#endif
		Result = Entry(&Host, SessionId, &Reply);
#if !PLATFORM_EXCEPTIONS_DISABLED
	}
	catch (...)
	{
	}
#endif
	if (Reply.StructSize != sizeof(Reply) || Reply.Version != UMF_GAME_INSTANCE_ABI_VERSION)
	{
		Result = UMF_ExtensionSignature;
	}
	else
	{
		Session = Reply;
		if (Result == UMF_ExtensionOk && (!Session.OpenWorld || !Session.Close))
		{
			Result = UMF_ExtensionInvalid;
		}
	}
	if (Result != UMF_ExtensionOk)
	{
		Error = FString::Printf(TEXT("%s: native GameInstance startup failed (%u)."), *Package.ModId, Result);
		return false;
	}
	return true;
}

uint32_t UMF_EXTENSION_CALL FNativeGameInstance::Log(uint64_t Session, UMF_NativeString Message)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	const FString* ModId = GameInstanceModIds.Find(Session);
	return ModId ? LogNativeMessage(*ModId, Message) : UMF_ExtensionExpired;
}

FNativeExtension::~FNativeExtension()
{
	Close();
}

bool FNativeExtension::Open(const Mod::Loader::FMountedPackage& Package, TSharedRef<FNativeGameInstance> InImage,
                            UModNativeExtensionInstance& Instance, TSharedRef<FModExtensionWorld> State, FString& Error)
{
	static const UMF_ExtensionHostV0 Host{sizeof(UMF_ExtensionHostV0),
	                                         UMF_NATIVE_SDK_ABI_VERSION,
	                                         &Register,
	                                         &Unregister,
	                                         &Next,
	                                         &FindHostQuery,
	                                         &Log,
	                                         &ResolveObject,
	                                         &Reference,
	                                         &ObjectPath};
	SessionId = AllocateToken();
	if (!SessionId)
	{
		Error = Package.ModId + TEXT(": could not allocate a native extension session.");
		return false;
	}
	Image = InImage;
	const auto& GameInstance = InImage->Session;
	World = State;
	Owner = &Instance;
	WorldSessions.Add(SessionId, AsShared());
	UMF_ExtensionSessionV0 Reply{
	    sizeof(UMF_ExtensionSessionV0), UMF_NATIVE_SDK_ABI_VERSION, 0, nullptr, nullptr, nullptr};
	uint32 Result = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
	try
	{
#endif
		Result = GameInstance.OpenWorld(GameInstance.User, &Host, SessionId, &Reply);
#if !PLATFORM_EXCEPTIONS_DISABLED
	}
	catch (...)
	{
	}
#endif
	if (Reply.StructSize == sizeof(Reply) && Reply.Version == UMF_NATIVE_SDK_ABI_VERSION)
	{
		Session = Reply;
	}
	else
	{
		Result = UMF_ExtensionSignature;
	}
	if (Result == UMF_ExtensionOk && !State->PreparationRegistrationError.IsEmpty())
	{
		Error = State->PreparationRegistrationError;
		return false;
	}
	if (Result != UMF_ExtensionOk)
	{
		Error = FString::Printf(TEXT("%s: native extension registration failed (%u)."), *Package.ModId, Result);
		return false;
	}
	return true;
}

bool FNativeExtension::NotifyWorldReady(FString& Error)
{
	if (!Session.WorldReady)
	{
		return true;
	}
	uint32 Result = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
	try
	{
#endif
		Result = Session.WorldReady(Session.User);
#if !PLATFORM_EXCEPTIONS_DISABLED
	}
	catch (...)
	{
	}
#endif
	if (Result != UMF_ExtensionOk)
	{
		const auto* Instance = Owner.Get();
		Error = FString::Printf(TEXT("%s: native World Ready callback failed (%u)."),
		                        Instance ? *Instance->GetModId() : TEXT("Unknown Mod"), Result);
		return false;
	}
	return true;
}

uint32 FNativeExtension::Reflect(const UMF_NativeReflectionRequestV0& Request, UMF_NativeReflectionReplyV0& Reply) const
{
	constexpr uint32 Limit = 1024 * 1024;
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (!Session.Reflect || !SessionId || !Owner.IsValid())
	{
		return UMF_ExtensionUnavailable;
	}
	if (Request.StructSize != sizeof(Request) || Reply.StructSize != sizeof(Reply) || Reply.Reserved ||
	    Request.Operation > UMF_NativeRestoreObject || Request.Name.Size > 128 ||
	    (Request.Name.Size && !Request.Name.Data) || Request.DataSize > Limit || (Request.DataSize && !Request.Data) ||
	    Reply.Capacity > Limit || (Reply.Capacity && !Reply.Data))
	{
		return UMF_ExtensionInvalid;
	}
	auto Response = Reply;
	Response.Size = 0;
	Reply.Size = 0;
	uint32 Result = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
	try
	{
#endif
		Result = Session.Reflect(Session.User, &Request, &Response);
#if !PLATFORM_EXCEPTIONS_DISABLED
	}
	catch (...)
	{
	}
#endif
	if (Response.StructSize != sizeof(Response) || Response.Data != Reply.Data || Response.Capacity != Reply.Capacity ||
	    Response.Size > Reply.Capacity || Response.Reserved)
	{
		return UMF_ExtensionInvalid;
	}
	if (Result == UMF_ExtensionOk)
	{
		Reply.Size = Response.Size;
	}
	return Result <= UMF_ExtensionCallbackFailed ? Result : UMF_ExtensionCallbackFailed;
}

void FNativeExtension::Close()
{
	if (!SessionId)
	{
		return;
	}
	Tokens.Reset();
	const auto Closing = Session;
	Session = {};
	if (Closing.Close)
	{
#if !PLATFORM_EXCEPTIONS_DISABLED
		try
		{
#endif
			Closing.Close(Closing.User);
#if !PLATFORM_EXCEPTIONS_DISABLED
		}
		catch (...)
		{
			UE_LOG(LogTemp, Error, TEXT("Native extension shutdown raised an exception."));
		}
#endif
	}
	WorldSessions.Remove(SessionId);
	SessionId = 0;
	ReleaseObjectAccess();
	Image.Reset();
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::Log(uint64_t Session, UMF_NativeString Message)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	const auto State = FindSession(Session);
	const auto* Instance = State ? State->Owner.Get() : nullptr;
	if (!Instance)
	{
		return UMF_ExtensionExpired;
	}
	return LogNativeMessage(Instance->GetModId(), Message);
}

} // namespace Mod::Extension
