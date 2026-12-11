// Copyright (c) 2026 Nelaric Contributors
#include "ModNativeExtension.h"

#include "Containers/StringConv.h"
#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "ModAPIHostSubsystem.h"
#include "ModExtensionSubsystem.h"
#include "ModExtensionWorld.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

namespace Mod::Extension
{
namespace
{
using API::EError;
using API::FNativeAccess;

uint64 LastToken = 0;
TMap<uint64, TWeakPtr<FNativeExtension>> Sessions;
TMap<uint64, FString> GameInstanceModIds;
using FNativeNext = TFunction<uint32(const void*, uint32, void*, uint32&)>;
TMap<uint64, TSharedRef<FNativeNext>> Continuations;

uint64 NewToken()
{
	return LastToken == MAX_uint64 ? 0 : ++LastToken;
}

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

uint32 Status(EError Error)
{
	static_assert(static_cast<uint32>(EError::QueueFull) == UMF_ExtensionQueueFull);
	return static_cast<uint32>(Error);
}

EError DecodeStatus(uint32 Value)
{
	return Value <= UMF_ExtensionQueueFull ? static_cast<EError>(Value) : EError::CallbackFailed;
}

bool ReadString(const char* Value, int32 Limit, FString& Out)
{
	Out.Reset();
	if (!Value)
	{
		return false;
	}
	for (int32 Index = 0; Index <= Limit; ++Index)
	{
		const char Ch = Value[Index];
		if (Ch == '\0')
		{
			return Index > 0;
		}
		if (Index == Limit || Ch < 33 || Ch > 126)
		{
			return false;
		}
		Out.AppendChar(static_cast<TCHAR>(Ch));
	}
	return false;
}

bool ReadIdentifier(UMF_NativeString Value, FString& Out)
{
	if (!Value.Data || !Value.Size || Value.Size > 128)
	{
		return false;
	}
	for (const char Ch : TArrayView<const char>(Value.Data, static_cast<int32>(Value.Size)))
	{
		if (Ch < 33 || Ch > 126)
		{
			return false;
		}
		Out.AppendChar(static_cast<TCHAR>(Ch));
	}
	return true;
}

struct FWireField
{
	const FProperty* Property;
	int32 SourceOffset;
	uint32 WireOffset;
	uint32 Size;
};

bool MakeFields(const UScriptStruct& Type, int32 Base, TArray<FWireField>& Fields, uint32& Size)
{
	for (TFieldIterator<FProperty> It(&Type, EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		const FProperty* Property = *It;
		const int32 Offset = Base + Property->GetOffset_ForInternal();
		if (const auto* Nested = CastField<FStructProperty>(Property))
		{
			if (!MakeFields(*Nested->Struct, Offset, Fields, Size))
			{
				return false;
			}
			continue;
		}
		const uint32 Width = Property->IsA<FBoolProperty>() ? 1 : Property->GetElementSize();
		Fields.Add({Property, Offset, Size, Width});
		Size += Width;
	}
	return Size <= 1024;
}

template <class T> uint32 WireSize()
{
	if constexpr (std::is_same_v<T, bool>)
	{
		return 1;
	}
	else
	{
		return sizeof(T);
	}
}

template <class T> void WriteScalar(uint8* Out, T Value)
{
	if constexpr (std::is_same_v<T, bool>)
	{
		*Out = Value ? 1 : 0;
	}
	else
	{
		FMemory::Memcpy(Out, &Value, sizeof(T));
	}
}

template <class T> bool ReadScalar(const uint8* In, T& Value)
{
	if constexpr (std::is_same_v<T, bool>)
	{
		Value = *In != 0;
		return *In <= 1;
	}
	else
	{
		FMemory::Memcpy(&Value, In, sizeof(T));
		if constexpr (std::is_floating_point_v<T>)
		{
			return FMath::IsFinite(Value);
		}
		else
		{
			return true;
		}
	}
}
} // namespace

struct FNativeExtension::FCallback
{
	UMF_ExtensionCallbackV1 Function = nullptr;
	UMF_ExtensionCallbackV2 SDKFunction = nullptr;
	uint64 User = 0;
	uint64 Session = 0;
	FPayloadType Type;
	FName SourceTypeId;
	FString SourceTypeSignature;
	TWeakPtr<FModExtensionWorld> World;
	FObjectKey OwnerKey;
	TWeakObjectPtr<UScriptStruct> Struct;
	TArray<FWireField> Fields;
	uint32 Size = 0;

	template <class T>
	bool Pack(const T& Value, uint64 ObjectContext, const TSharedRef<const uint8>& Lifetime, uint8* Out) const
	{
		if constexpr (!std::is_same_v<T, FPayload>)
		{
			WriteScalar(Out, Value);
		}
		else if (Type.NativeCallSize > 0)
		{
			const auto Bytes = Value.GetNativeCall();
			if (Bytes.Num() != Type.NativeCallSize)
			{
				return false;
			}
			FMemory::Memcpy(Out, Bytes.GetData(), Size);
		}
		else if (Type.IsObject())
		{
			uint64 Token = 0;
			if (const UObject* Object = Value.GetObject())
			{
				const auto State = World.Pin();
				const auto* Caller = State ? State->Callers.Find(OwnerKey) : nullptr;
				if (!Caller || !State->APIHostOwner.IsValid() ||
				    State->APIHostOwner->GetRegistry() != State->APIRegistry || !State->APIRegistry)
				{
					return false;
				}
				auto Binding = State->APIRegistry->BindPayload(*Caller, *const_cast<UObject*>(Object), Type.TypeId,
				                                               *Type.Signature);
				if (!Binding.IsSuccess())
				{
					return false;
				}
				auto Borrow = Binding.GetValue().Borrow(Lifetime);
				if (!Borrow.IsSuccess())
				{
					return false;
				}
				auto Published = FNativeAccess::Publish(ObjectContext, MoveTemp(Borrow.GetValue()));
				if (!Published.IsSuccess())
				{
					return false;
				}
				Token = Published.GetValue();
			}
			else if (!Value.IsNullObject())
			{
				return false;
			}
			WriteScalar(Out, Token);
		}
		else
		{
			if (!Struct.IsValid() || Value.GetStruct().GetScriptStruct() != Struct.Get())
			{
				return false;
			}
			for (const auto& Field : Fields)
			{
				const auto* Data = Value.GetStruct().GetMemory() + Field.SourceOffset;
				if (const auto* Boolean = CastField<FBoolProperty>(Field.Property))
				{
					WriteScalar(Out + Field.WireOffset, Boolean->GetPropertyValue(Data));
				}
				else
				{
					FMemory::Memcpy(Out + Field.WireOffset, Data, Field.Size);
				}
			}
		}
		return true;
	}

	template <class T> bool Unpack(const uint8* In, uint64 ObjectContext, T& Out) const
	{
		if constexpr (!std::is_same_v<T, FPayload>)
		{
			return ReadScalar(In, Out);
		}
		else if (Type.NativeCallSize > 0)
		{
			Out = FPayload::FromNativeCall(TArray<uint8>(In, Type.NativeCallSize));
			return true;
		}
		else if (Type.IsObject())
		{
			uint64 Token = 0;
			ReadScalar(In, Token);
			if (Token == 0)
			{
				Out = FPayload::FromObject(nullptr);
				return true;
			}
			auto Binding = FNativeAccess::ResolveAnyObject(ObjectContext, Token);
			if (!Binding.IsSuccess())
			{
				return false;
			}
			auto Object = FNativeAccess::ReadPayloadObject(Binding.GetValue());
			if (!Object.IsSuccess())
			{
				return false;
			}
			Out = FPayload::FromObject(Object.GetValue());
			return true;
		}
		else
		{
			auto* StructType = Struct.Get();
			if (!StructType)
			{
				return false;
			}
			FInstancedStruct Value(StructType);
			for (const auto& Field : Fields)
			{
				uint8* Data = Value.GetMutableMemory() + Field.SourceOffset;
				const uint8* Wire = In + Field.WireOffset;
				if (const auto* Boolean = CastField<FBoolProperty>(Field.Property))
				{
					bool Parsed = false;
					if (!ReadScalar(Wire, Parsed))
					{
						return false;
					}
					Boolean->SetPropertyValue(Data, Parsed);
				}
				else if (Field.Property->IsA<FFloatProperty>())
				{
					float Parsed = 0;
					if (!ReadScalar(Wire, Parsed))
					{
						return false;
					}
					CastFieldChecked<FFloatProperty>(Field.Property)->SetPropertyValue(Data, Parsed);
				}
				else if (Field.Property->IsA<FDoubleProperty>())
				{
					double Parsed = 0;
					if (!ReadScalar(Wire, Parsed))
					{
						return false;
					}
					CastFieldChecked<FDoubleProperty>(Field.Property)->SetPropertyValue(Data, Parsed);
				}
				else
				{
					FMemory::Memcpy(Data, Wire, Field.Size);
				}
			}
			Out = FPayload::FromStruct(*StructType, Value.GetMemory());
			return true;
		}
	}

	template <class T>
	EError Invoke(UObject& Source, const T& Value, UMF_ExtensionReplyV1& Reply, T& Output,
	              const TNext<T>* NextCall = nullptr) const
	{
		TArray<uint64, TInlineAllocator<128>> InputStorage, OutputStorage;
		const int32 Words = static_cast<int32>((uint64(Size) + sizeof(uint64) - 1) / sizeof(uint64));
		InputStorage.SetNumUninitialized(Words);
		OutputStorage.SetNumZeroed(Words);
		auto* Input = reinterpret_cast<uint8*>(InputStorage.GetData());
		auto* OutputBytes = reinterpret_cast<uint8*>(OutputStorage.GetData());
		TSharedRef<const uint8> Lifetime = MakeShared<uint8>(0);
		uint64 ObjectContext = 0;
		uint64 SourceObject = 0;
		const uint64 NextToken = NextCall ? NewToken() : 0;
		ON_SCOPE_EXIT
		{
			if (NextToken)
			{
				Continuations.Remove(NextToken);
			}
			if (ObjectContext)
			{
				FNativeAccess::Close(ObjectContext);
			}
		};
		if (Type.IsObject() || !SourceTypeId.IsNone())
		{
			const auto State = World.Pin();
			const auto* Caller = State ? State->Callers.Find(OwnerKey) : nullptr;
			if (!Caller || !State->APIHostOwner.IsValid() || !State->APIRegistry ||
			    State->APIHostOwner->GetRegistry() != State->APIRegistry)
			{
				return EError::BindingExpired;
			}
			const auto Open = FNativeAccess::Open(*State->APIRegistry, *Caller, false);
			if (!Open.IsSuccess())
			{
				return Open.GetError();
			}
			ObjectContext = Open.GetValue().Context;
			if (!SourceTypeId.IsNone())
			{
				auto View =
				    State->APIRegistry->BindWorldObject(*Caller, Source, SourceTypeId, *SourceTypeSignature, false);
				if (!View.IsSuccess())
				{
					return View.GetError();
				}
				auto Borrow = View.GetValue().Borrow(Lifetime);
				if (!Borrow.IsSuccess())
				{
					return Borrow.GetError();
				}
				auto Published = FNativeAccess::Publish(ObjectContext, MoveTemp(Borrow.GetValue()));
				if (!Published.IsSuccess())
				{
					return Published.GetError();
				}
				SourceObject = Published.GetValue();
			}
		}
		if (!Pack(Value, ObjectContext, Lifetime, Input) || (NextCall && !NextToken))
		{
			return EError::InvalidArgument;
		}
		if (NextCall)
		{
			Continuations.Add(NextToken, MakeShared<FNativeNext>(
			                                 [this, NextCall, ObjectContext, Lifetime](const void* Arg, uint32 Bytes,
			                                                                           void* Out, uint32& Committed)
			                                 {
				                                 T NextInput{};
				                                 if (!Arg || !Out || Bytes != Size ||
				                                     !Unpack(static_cast<const uint8*>(Arg), ObjectContext, NextInput))
				                                 {
					                                 return Status(EError::InvalidArgument);
				                                 }
				                                 const auto Result = (*NextCall)(MoveTemp(NextInput));
				                                 Committed = Result.bCommitted ? 1 : 0;
				                                 return Result.Error != EError::None ||
				                                                Pack(Result.Value, ObjectContext, Lifetime,
				                                                     static_cast<uint8*>(Out))
				                                            ? Status(Result.Error)
				                                            : Status(EError::ObjectUnavailable);
			                                 }));
		}
		Reply = {sizeof(UMF_ExtensionReplyV1), UMF_ExtensionContinue, 0, 0, Size, OutputBytes};
		uint32 Code = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
		try
		{
#endif
			if (SDKFunction)
			{
				const UMF_ExtensionCallV2 Call{
				    sizeof(UMF_ExtensionCallV2), Size, Session, ObjectContext, SourceObject, NextToken, Input};
				Code = SDKFunction(User, &Call, &Reply);
			}
			else
			{
				const UMF_ExtensionCallV1 Call{sizeof(UMF_ExtensionCallV1), Size, ObjectContext, NextToken, Input};
				Code = Function(User, &Call, &Reply);
			}
#if !PLATFORM_EXCEPTIONS_DISABLED
		}
		catch (...)
		{
			return EError::CallbackFailed;
		}
#endif
		if (Code != UMF_ExtensionOk)
		{
			return DecodeStatus(Code);
		}
		if (Reply.StructSize != sizeof(Reply) || Reply.Value != OutputBytes || Reply.ValueSize != Size ||
		    Reply.Action > UMF_ExtensionStop || Reply.Committed > 1 || Reply.Reserved)
		{
			return EError::InvalidArgument;
		}
		if (Reply.Action != UMF_ExtensionContinue && !Unpack(OutputBytes, ObjectContext, Output))
		{
			return EError::InvalidArgument;
		}
		return EError::None;
	}
};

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
	Entries = Library.Open(Package, Error);
	if (!Entries.GameInstance)
	{
		return Entries.V1 || Entries.V2;
	}
	SessionId = NewToken();
	if (!SessionId)
	{
		Error = Package.ModId + TEXT(": could not allocate a native GameInstance session.");
		return false;
	}
	GameInstanceModIds.Add(SessionId, Package.ModId);
	static const UMF_GameInstanceHostV1 Host{sizeof(UMF_GameInstanceHostV1), UMF_GAME_INSTANCE_ABI_VERSION, &Log};
	UMF_GameInstanceSessionV1 Reply{sizeof(Reply), UMF_GAME_INSTANCE_ABI_VERSION, 0, nullptr, nullptr};
	uint32 Result = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
	try
	{
#endif
		Result = Entries.GameInstance(&Host, SessionId, &Reply);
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
	static const UMF_ExtensionHostV1 Host{
	    sizeof(UMF_ExtensionHostV1), UMF_EXTENSION_ABI_VERSION, &Register, &Unregister, &Next, &FindHostQuery};
	static const UMF_ExtensionHostV2 SDKHost{sizeof(UMF_ExtensionHostV2),
	                                         UMF_NATIVE_SDK_ABI_VERSION,
	                                         &RegisterSDK,
	                                         &Unregister,
	                                         &Next,
	                                         &FindHostQuery,
	                                         &Log,
	                                         &ResolveObject,
	                                         &Reference,
	                                         &ObjectPath};
	SessionId = NewToken();
	if (!SessionId)
	{
		Error = Package.ModId + TEXT(": could not allocate a native extension session.");
		return false;
	}
	Image = InImage;
	const auto& Entries = InImage->Entries;
	const auto& GameInstance = InImage->Session;
	World = State;
	Owner = &Instance;
	const bool bSDK = GameInstance.OpenWorld || Entries.V2;
	ABIVersion = bSDK ? UMF_NATIVE_SDK_ABI_VERSION : UMF_EXTENSION_ABI_VERSION;
	Sessions.Add(SessionId, AsShared());
	UMF_ExtensionSessionV1 Prepared{sizeof(UMF_ExtensionSessionV1), 0, 0, nullptr};
	UMF_ExtensionSessionV2 SDK{
	    sizeof(UMF_ExtensionSessionV2), UMF_NATIVE_SDK_ABI_VERSION, 0, nullptr, nullptr, nullptr};
	uint32 Result = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
	try
	{
#endif
		if (GameInstance.OpenWorld)
		{
			Result = GameInstance.OpenWorld(GameInstance.User, &SDKHost, SessionId, &SDK);
		}
		else
		{
			Result = Entries.V2 ? Entries.V2(&SDKHost, SessionId, &SDK) : Entries.V1(&Host, SessionId, &Prepared);
		}
#if !PLATFORM_EXCEPTIONS_DISABLED
	}
	catch (...)
	{
	}
#endif
	if (bSDK)
	{
		if (SDK.StructSize == sizeof(SDK) && SDK.Version == UMF_NATIVE_SDK_ABI_VERSION)
		{
			Shutdown = {sizeof(Shutdown), 0, SDK.User, SDK.Close};
			Lifecycle = SDK.Notify;
			Reflection = SDK.Reflect;
		}
		else
		{
			Result = UMF_ExtensionSignature;
		}
	}
	else if (Prepared.StructSize == sizeof(Prepared) && Prepared.Reserved == 0)
	{
		Shutdown = Prepared;
	}
	else
	{
		Result = UMF_ExtensionInvalid;
	}
	if (Result == UMF_ExtensionOk && !State->RegistrationError.IsEmpty())
	{
		Error = State->RegistrationError;
		return false;
	}
	if (Result != UMF_ExtensionOk)
	{
		Error = FString::Printf(TEXT("%s: native extension registration failed (%u)."), *Package.ModId, Result);
		return false;
	}
	return Notify(UMF_NativeLoadCompleted, Error);
}

bool FNativeExtension::Notify(UMF_NativeLifecycle Phase, FString& Error)
{
	if (!Lifecycle)
	{
		return true;
	}
	uint32 Result = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
	try
	{
#endif
		Result = Lifecycle(Shutdown.User, Phase);
#if !PLATFORM_EXCEPTIONS_DISABLED
	}
	catch (...)
	{
	}
#endif
	if (Result != UMF_ExtensionOk)
	{
		const auto* Instance = Owner.Get();
		Error =
		    FString::Printf(TEXT("%s: native lifecycle phase %u failed (%u)."),
		                    Instance ? *Instance->GetModId() : TEXT("Unknown Mod"), static_cast<uint32>(Phase), Result);
		return false;
	}
	return true;
}

uint32 FNativeExtension::Reflect(const UMF_NativeReflectionRequestV2& Request, UMF_NativeReflectionReplyV2& Reply) const
{
	constexpr uint32 Limit = 1024 * 1024;
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (!Reflection || ABIVersion != UMF_NATIVE_SDK_ABI_VERSION || !SessionId || !Owner.IsValid())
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
		Result = Reflection(Shutdown.User, &Request, &Response);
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
	const UMF_ExtensionSessionV1 Closing = Shutdown;
	Shutdown = {};
	Lifecycle = nullptr;
	Reflection = nullptr;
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
	Sessions.Remove(SessionId);
	SessionId = 0;
	ABIVersion = 0;
	if (PersistentContext.Context)
	{
		FNativeAccess::Close(PersistentContext.Context);
		PersistentContext = {};
	}
	ObjectLeases.Reset();
	RetainableObjects.Reset();
	const auto State = World.Pin();
	for (const auto& [Alias, Provider] : PlayerProviders)
	{
		FNativeAccess::Close(Provider.Context.Context);
		if (State && State->APIHostOwner.IsValid() && State->APIHostOwner->GetRegistry() == State->APIRegistry)
		{
			State->APIRegistry->RevokeCaller(Provider.Caller);
		}
	}
	PlayerProviders.Reset();
	Image.Reset();
}

uint32 FNativeExtension::Add(const UMF_ExtensionRegistrationV1& Registration, uint64& Token,
                             const UMF_ExtensionRegistrationV2* SDK, const char* SourceTypeId)
{
	const auto State = World.Pin();
	auto* Instance = Owner.Get();
	auto* Current = State ? State->World.Get() : nullptr;
	auto* Extensions = Current ? Current->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	if (!Extensions || !Instance || Tokens.Num() >= 256)
	{
		return UMF_ExtensionExpired;
	}
	FString Id, Signature, Key;
	if (Registration.StructSize != sizeof(Registration) || Registration.Stage > UMF_ExtensionOn ||
	    Registration.Operations > 31 || !(SDK ? SDK->Callback != nullptr : Registration.Callback != nullptr) ||
	    !ReadString(Registration.Id, 128, Id) || !ReadString(Registration.Signature, 64, Signature) ||
	    !ReadString(Registration.Key, 96, Key))
	{
		return UMF_ExtensionInvalid;
	}
	const FName ChannelId(Id);
	const auto* Found = State->FindDefinition(ChannelId);
	if (!Found)
	{
		return UMF_ExtensionUnknown;
	}
	const auto& Definition = *Found;
	if (Signature != Definition.Signature)
	{
		return UMF_ExtensionSignature;
	}
	FHandler Handler;
	Handler.Key = FName(Key);
	Handler.Target = Instance;
	Handler.Stage = static_cast<EStage>(Registration.Stage);
	Handler.Operations = static_cast<EOperation>(Registration.Operations);
	Handler.Order.Priority = Registration.Priority;
	if (SDK)
	{
		const auto CopyOrder = [](const char* const* Names, uint32 Count, TArray<FString>& Out)
		{
			if (Count > 32 || (Count && !Names))
			{
				return false;
			}
			for (uint32 Index = 0; Index < Count; ++Index)
			{
				FString Name;
				if (!ReadString(Names[Index], 96, Name))
				{
					return false;
				}
				Out.Add(MoveTemp(Name));
			}
			return true;
		};
		if (!CopyOrder(SDK->Before, SDK->BeforeCount, Handler.Order.Before) ||
		    !CopyOrder(SDK->After, SDK->AfterCount, Handler.Order.After))
		{
			return UMF_ExtensionInvalid;
		}
	}
	const auto Callback = MakeShared<FCallback>();
	Callback->Function = Registration.Callback;
	Callback->User = Registration.User;
	Callback->Session = SessionId;
	Callback->World = State;
	Callback->OwnerKey = FObjectKey(Instance);
	Callback->Type = Definition.Payload;
	if (SDK)
	{
		Callback->SDKFunction = SDK->Callback;
		Callback->SourceTypeId = Definition.SourceTypeId;
		Callback->SourceTypeSignature = Definition.SourceTypeSignature;
		if (SourceTypeId)
		{
			FString TypeId;
			if (!ReadString(SourceTypeId, 128, TypeId) || !State->APIRegistry)
			{
				return UMF_ExtensionInvalid;
			}
			Callback->SourceTypeId = FName(TypeId);
			if (!State->RestrictInheritedSource(Definition, Callback->SourceTypeId, Callback->SourceTypeSignature,
			                                    Handler))
			{
				return UMF_ExtensionSignature;
			}
		}
		if (!Callback->SourceTypeId.IsNone() && !State->Callers.Contains(Callback->OwnerKey))
		{
			if (!State->APIRegistry || !State->APIHostOwner.IsValid() ||
			    State->APIHostOwner->GetRegistry() != State->APIRegistry)
			{
				return UMF_ExtensionUnavailable;
			}
			auto Caller = State->CreateAPICaller(Instance->GetModId());
			if (!Caller.IsSuccess())
			{
				return Status(Caller.GetError());
			}
			State->Callers.Add(Callback->OwnerKey, MoveTemp(Caller.GetValue()));
		}
	}
	if (Definition.Payload.IsStruct())
	{
		auto* Type = Cast<UScriptStruct>(Definition.Payload.Struct.ResolveObject());
		if (!Type || !MakeFields(*Type, 0, Callback->Fields, Callback->Size))
		{
			return UMF_ExtensionSignature;
		}
		Callback->Struct = Type;
	}
	const auto Install = [&]<class T>()
	{
		if constexpr (!std::is_same_v<T, FPayload>)
		{
			Callback->Size = WireSize<T>();
		}
		else if (Definition.Payload.IsObject())
		{
			Callback->Size = sizeof(uint64);
		}
		else if (Definition.Payload.NativeCallSize > 0)
		{
			Callback->Size = Definition.Payload.NativeCallSize;
		}
		THandlerCalls<T, UObject&> Calls;
		if (Handler.Stage == EStage::Event)
		{
			Calls.Event = [Callback](UObject& Source, T Value)
			{
				UMF_ExtensionReplyV1 Reply{};
				T Unused{};
				const auto Error = Callback->Invoke(Source, Value, Reply, Unused);
				return Error == EError::None && (Reply.Action != UMF_ExtensionContinue || Reply.Committed)
				           ? EError::InvalidArgument
				           : Error;
			};
		}
		else if (Handler.Operations == EOperation::Wrap || Handler.Operations == EOperation::Replace)
		{
			const auto Invoke = [Callback](UObject& Source, T Value, const TNext<T>* NextCall)
			{
				UMF_ExtensionReplyV1 Reply{};
				T Output{};
				auto Error = Callback->Invoke(Source, Value, Reply, Output, NextCall);
				if (Error == EError::None && Reply.Action != UMF_ExtensionWrite)
				{
					Error = EError::InvalidArgument;
				}
				return TCoreResult<T>{MoveTemp(Output), Error, Reply.Committed == 1};
			};
			if (Handler.Operations == EOperation::Wrap)
			{
				Calls.Wrap = [Invoke](UObject& Source, T Value, const TNext<T>& NextCall)
				{ return Invoke(Source, MoveTemp(Value), &NextCall); };
			}
			else
			{
				Calls.Replace = [Invoke](UObject& Source, T Value) { return Invoke(Source, MoveTemp(Value), nullptr); };
			}
		}
		else
		{
			Calls.Hook = [Callback](UObject& Source, T Value)
			{
				UMF_ExtensionReplyV1 Reply{};
				T Output{};
				THookDecision<T> Decision;
				Decision.Error = Callback->Invoke(Source, Value, Reply, Output);
				if (Decision.Error == EError::None && Reply.Committed)
				{
					Decision.Error = EError::InvalidArgument;
				}
				if (Decision.Error == EError::None && Reply.Action != UMF_ExtensionContinue)
				{
					Decision.Value = MoveTemp(Output);
					Decision.bCancel = Reply.Action == UMF_ExtensionStop;
				}
				return Decision;
			};
		}
		Handler.SetSourceCalls<T>(MoveTemp(Calls));
	};
	switch (Definition.Scalar)
	{
	case EScalar::Float:
		Install.template operator()<float>();
		break;
	case EScalar::Double:
		Install.template operator()<double>();
		break;
	case EScalar::Int32:
		Install.template operator()<int32>();
		break;
	case EScalar::Int64:
		Install.template operator()<int64>();
		break;
	case EScalar::Bool:
		Install.template operator()<bool>();
		break;
	case EScalar::Byte:
		Install.template operator()<uint8>();
		break;
	case EScalar::Projected:
		Install.template operator()<FPayload>();
		break;
	}
	const uint64 IdToken = NewToken();
	if (!IdToken)
	{
		return UMF_ExtensionInvalid;
	}
	const auto Result = Extensions->Register(*Instance, ChannelId, Signature, MoveTemp(Handler));
	if (!Result.IsSuccess())
	{
		return Status(Result.GetError());
	}
	Tokens.Add(IdToken, Result.GetValue());
	Token = IdToken;
	return UMF_ExtensionOk;
}

uint32 FNativeExtension::Remove(uint64 Token)
{
	const auto State = World.Pin();
	auto* Instance = Owner.Get();
	auto* Current = State ? State->World.Get() : nullptr;
	auto* Extensions = Current ? Current->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	FSubscription Subscription;
	if (!Extensions || !Instance || !Tokens.RemoveAndCopyValue(Token, Subscription))
	{
		return UMF_ExtensionExpired;
	}
	Extensions->Unregister(*Instance, Subscription);
	return UMF_ExtensionOk;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::Register(uint64_t Session,
                                                       const UMF_ExtensionRegistrationV1* Registration, uint64_t* Token)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (!Registration || !Token)
	{
		return UMF_ExtensionInvalid;
	}
	*Token = 0;
	const auto State = Sessions.FindRef(Session).Pin();
	uint64 SubscriptionToken = 0;
	const uint32 Status = State ? State->Add(*Registration, SubscriptionToken) : UMF_ExtensionExpired;
	*Token = SubscriptionToken;
	return Status;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::Unregister(uint64_t Session, uint64_t Token)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	const auto State = Sessions.FindRef(Session).Pin();
	return State ? State->Remove(Token) : UMF_ExtensionExpired;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::RegisterSDK(uint64_t Session,
                                                          const UMF_ExtensionRegistrationV2* Registration,
                                                          uint64_t* Token)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (!Registration || !Token ||
	    (Registration->StructSize != sizeof(*Registration) &&
	     Registration->StructSize != sizeof(UMF_ExtensionSourceRegistrationV2)))
	{
		return UMF_ExtensionInvalid;
	}
	*Token = 0;
	const auto State = Sessions.FindRef(Session).Pin();
	if (!State || State->ABIVersion != UMF_NATIVE_SDK_ABI_VERSION)
	{
		return UMF_ExtensionExpired;
	}
	const UMF_ExtensionRegistrationV1 Common{sizeof(Common),         Registration->Stage, Registration->Operations,
	                                         Registration->Priority, Registration->Id,    Registration->Signature,
	                                         Registration->Key,      Registration->User,  nullptr};
	const auto* SourceRegistration = Registration->StructSize == sizeof(UMF_ExtensionSourceRegistrationV2)
	                                     ? reinterpret_cast<const UMF_ExtensionSourceRegistrationV2*>(Registration)
	                                     : nullptr;
	uint64 Subscription = 0;
	const uint32 Result =
	    State->Add(Common, Subscription, Registration, SourceRegistration ? SourceRegistration->SourceTypeId : nullptr);
	*Token = Subscription;
	return Result;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::Next(uint64_t Token, const void* Input, uint32_t Size, void* Output,
                                                   uint32_t* Committed)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (!Committed)
	{
		return UMF_ExtensionInvalid;
	}
	*Committed = 0;
	const auto* Entry = Continuations.Find(Token);
	const TSharedPtr<FNativeNext> Call = Entry ? TSharedPtr<FNativeNext>(*Entry) : nullptr;
	uint32 CommittedValue = 0;
	const uint32 Status = Call ? (*Call)(Input, Size, Output, CommittedValue) : UMF_ExtensionExpired;
	*Committed = CommittedValue;
	return Status;
}

void* UMF_EXTENSION_CALL FNativeExtension::FindHostQuery(const char* Module, const char* Symbol)
{
	FString ModuleName, SymbolName;
	return IsInGameThread() && ReadString(Module, 128, ModuleName) && ReadString(Symbol, 256, SymbolName)
	           ? FNativeAccess::FindHostQuery(*ModuleName, *SymbolName)
	           : nullptr;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::Log(uint64_t Session, UMF_NativeString Message)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	const auto State = Sessions.FindRef(Session).Pin();
	const auto* Instance = State ? State->Owner.Get() : nullptr;
	if (!Instance)
	{
		return UMF_ExtensionExpired;
	}
	return LogNativeMessage(Instance->GetModId(), Message);
}

bool FNativeExtension::OwnsContext(uint64 Context) const
{
	const auto State = World.Pin();
	const auto* Instance = Owner.Get();
	const auto* Caller = State && Instance ? State->Callers.Find(FObjectKey(Instance)) : nullptr;
	if (Caller && FNativeAccess::OwnsContext(Context, *Caller))
	{
		return true;
	}
	for (const auto& [Alias, Provider] : PlayerProviders)
	{
		if (Provider.Context.Context == Context)
		{
			return FNativeAccess::OwnsContext(Context, Provider.Caller);
		}
	}
	return false;
}

uint32 FNativeExtension::ResolveObjectAlias(uint32 Operation, FName Alias, FName Type, UMF_NativeObjectHandle& Out)
{
	const auto State = World.Pin();
	const auto* Instance = Owner.Get();
	auto* Current = State ? State->World.Get() : nullptr;
	if (!Instance || !Current || State->Phase != FModExtensionWorld::EState::Ready || Current->bIsTearingDown ||
	    !State->APIRegistry || !State->APIHostOwner.IsValid() ||
	    State->APIHostOwner->GetRegistry() != State->APIRegistry)
	{
		return UMF_ExtensionNotReady;
	}
	++State->Depth;
	ON_SCOPE_EXIT
	{
		State->FinishDispatch();
	};
	if (Operation == UMF_NativeFindPlayerProvider)
	{
		const auto* Rule = State->FindPlayerRule(*Instance, Alias, Type);
		if (!Rule)
		{
			return UMF_ExtensionDenied;
		}
		auto* Player = Rule->Player.Get();
		const auto* FoundSignature = State->APIRegistry->FindLocalPlayerSignature(Type);
		if (!Player || Player->GetWorld() != Current || !FoundSignature)
		{
			return UMF_ExtensionUnavailable;
		}
		if (auto* Existing = PlayerProviders.Find(Alias))
		{
			if (FNativeAccess::OwnsContext(Existing->Context.Context, Existing->Caller))
			{
				Out = {Existing->Context.Context, Existing->Context.Scope};
				return UMF_ExtensionOk;
			}
			PlayerProviders.Remove(Alias);
		}
		if (PlayerProviders.Num() >= 64)
		{
			return UMF_ExtensionConflict;
		}
		const FString Signature = *FoundSignature;
		auto Provider = State->OpenLocalPlayer(Player, Type, *Signature, Instance->GetModId());
		if (!Provider.IsSuccess())
		{
			return Status(Provider.GetError());
		}
		auto& Bound = Provider.GetValue();
		Out = {Bound.Native.Context, Bound.Native.Scope};
		PlayerProviders.Add(Alias, {MoveTemp(Bound.Caller), Bound.Native});
		return UMF_ExtensionOk;
	}
	const auto* Entry = State->FindObjectRule(*Instance, Alias, Type);
	if (!Entry)
	{
		return UMF_ExtensionDenied;
	}
	const FNativeObjectRule Rule = *Entry;
	FString Signature;
	State->APIRegistry->FindWorldType(Type, Signature);
	if (Signature.IsEmpty())
	{
		return UMF_ExtensionUnknown;
	}
	UObject* Object = Rule.Object.Get();
	if (Operation != UMF_NativeFindObject)
	{
		if (Rule.Class.IsNull() || (Operation == UMF_NativeCreateObject && !Rule.bCreate))
		{
			return UMF_ExtensionDenied;
		}
		UClass* Class = Rule.Class.TryLoadClass<UObject>();
		if (State->Phase != FModExtensionWorld::EState::Ready || !State->APIHostOwner.IsValid() ||
		    State->APIHostOwner->GetRegistry() != State->APIRegistry)
		{
			return UMF_ExtensionExpired;
		}
		const UClass* ViewClass = State->APIRegistry->FindWorldType(Type, Signature);
		if (!IsValid(Class) || !ViewClass || !Class->IsChildOf(ViewClass) ||
		    !Class->GetPathName().Equals(Rule.Class.ToString(), ESearchCase::CaseSensitive))
		{
			return UMF_ExtensionUnavailable;
		}
		if (Operation == UMF_NativeLoadClass)
		{
			return UMF_ExtensionOk;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
		    Class->IsChildOf(AActor::StaticClass()) || Class->IsChildOf(UActorComponent::StaticClass()))
		{
			return UMF_ExtensionDenied;
		}
		Object = NewObject<UObject>(Current, Class, NAME_None, RF_Transient);
	}
	if (!IsValid(Object) || State->Phase != FModExtensionWorld::EState::Ready || !State->APIHostOwner.IsValid() ||
	    State->APIHostOwner->GetRegistry() != State->APIRegistry)
	{
		return UMF_ExtensionUnavailable;
	}
	const FObjectKey Key(Instance);
	if (!State->Callers.Contains(Key))
	{
		auto Added = State->CreateAPICaller(Instance->GetModId());
		if (!Added.IsSuccess())
		{
			return Status(Added.GetError());
		}
		State->Callers.Add(Key, MoveTemp(Added.GetValue()));
	}
	const auto& Caller = State->Callers.FindChecked(Key);
	if (!PersistentContext.Context)
	{
		const auto Open = FNativeAccess::Open(*State->APIRegistry, Caller, false);
		if (!Open.IsSuccess())
		{
			return Status(Open.GetError());
		}
		PersistentContext = Open.GetValue();
	}
	auto View = State->APIRegistry->BindWorldObject(Caller, *Object, Type, *Signature, Rule.bReadOnly,
	                                                Operation == UMF_NativeCreateObject);
	if (!View.IsSuccess())
	{
		return Status(View.GetError());
	}
	auto Published = FNativeAccess::Publish(PersistentContext.Context, MoveTemp(View.GetValue()));
	if (!Published.IsSuccess())
	{
		return Status(Published.GetError());
	}
	const auto Token = Published.GetValue();
	if (Rule.bRetain)
	{
		RetainableObjects.Add(Token);
	}
	Out = {PersistentContext.Context, Token};
	return UMF_ExtensionOk;
}

uint32 FNativeExtension::ManageReference(uint32 Operation, UMF_NativeObjectHandle Handle)
{
	if (Operation == UMF_NativeReleaseReference)
	{
		auto* Lease = Handle.Context == PersistentContext.Context ? ObjectLeases.Find(Handle.Object) : nullptr;
		if (!Lease)
		{
			return UMF_ExtensionExpired;
		}
		if (--Lease->Count == 0)
		{
			ObjectLeases.Remove(Handle.Object);
		}
		return UMF_ExtensionOk;
	}
	const auto State = World.Pin();
	if (!State || State->Phase != FModExtensionWorld::EState::Ready || !OwnsContext(Handle.Context))
	{
		return UMF_ExtensionExpired;
	}
	const auto Binding = FNativeAccess::ResolveAnyObject(Handle.Context, Handle.Object);
	if (!Binding.IsSuccess())
	{
		return Status(Binding.GetError());
	}
	if (Operation == UMF_NativeValidateReference)
	{
		return UMF_ExtensionOk;
	}
	if (Handle.Context != PersistentContext.Context || !RetainableObjects.Contains(Handle.Object))
	{
		return UMF_ExtensionDenied;
	}
	const auto Object = FNativeAccess::ReadPayloadObject(Binding.GetValue());
	if (!Object.IsSuccess())
	{
		return Status(Object.GetError());
	}
	if (auto* Lease = ObjectLeases.Find(Handle.Object))
	{
		if (Lease->Count == MAX_uint32)
		{
			return UMF_ExtensionConflict;
		}
		++Lease->Count;
	}
	else
	{
		if (ObjectLeases.Num() >= 256)
		{
			return UMF_ExtensionConflict;
		}
		ObjectLeases.Add(Handle.Object, {TStrongObjectPtr<UObject>(const_cast<UObject*>(Object.GetValue())), 1});
	}
	return UMF_ExtensionOk;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::ResolveObject(uint64_t Session, uint32_t Operation,
                                                            UMF_NativeString Alias, UMF_NativeString Type,
                                                            UMF_NativeObjectHandle* Out)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	FString AliasText, TypeText;
	if (!Out || Operation > UMF_NativeFindPlayerProvider || !ReadIdentifier(Alias, AliasText) ||
	    !ReadIdentifier(Type, TypeText))
	{
		return UMF_ExtensionInvalid;
	}
	*Out = {};
	const auto Extension = Sessions.FindRef(Session).Pin();
	return Extension && Extension->ABIVersion == UMF_NATIVE_SDK_ABI_VERSION
	           ? Extension->ResolveObjectAlias(Operation, FName(AliasText), FName(TypeText), *Out)
	           : UMF_ExtensionExpired;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::Reference(uint64_t Session, uint32_t Operation,
                                                        UMF_NativeObjectHandle Object)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (Operation > UMF_NativeReleaseReference || !Object.Context || !Object.Object)
	{
		return UMF_ExtensionInvalid;
	}
	const auto Extension = Sessions.FindRef(Session).Pin();
	return Extension && Extension->ABIVersion == UMF_NATIVE_SDK_ABI_VERSION
	           ? Extension->ManageReference(Operation, Object)
	           : UMF_ExtensionExpired;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::ObjectPath(uint64_t Session, UMF_NativeObjectHandle Object,
                                                         uint32_t Writable, char* Buffer, uint32_t Capacity,
                                                         uint32_t* OutSize)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (Writable > 1 || !Buffer || !OutSize || Capacity > 4096)
	{
		return UMF_ExtensionInvalid;
	}
	*OutSize = 0;
	const auto Extension = Sessions.FindRef(Session).Pin();
	if (!Extension || Extension->ABIVersion != UMF_NATIVE_SDK_ABI_VERSION || !Extension->OwnsContext(Object.Context))
	{
		return UMF_ExtensionExpired;
	}
	FString Path;
	if (!FNativeAccess::ReadSDKObjectPath(Object.Context, Object.Object, Writable != 0, Path))
	{
		return UMF_ExtensionUnavailable;
	}
	const FTCHARToUTF8 Bytes(*Path, Path.Len());
	const auto Size = static_cast<uint32>(Bytes.Length());
	if (Size > Capacity)
	{
		return UMF_ExtensionInvalid;
	}
	FMemory::Memcpy(Buffer, Bytes.Get(), Size);
	*OutSize = Size;
	return UMF_ExtensionOk;
}
} // namespace Mod::Extension
