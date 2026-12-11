// Copyright (c) 2026 Nelaric Contributors
// Validates native registrations and marshals extension callbacks and continuations.
#include "ModNativeExtension.h"

#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "ModAPIHostSubsystem.h"
#include "ModExtensionWorld.h"
#include "UObject/UnrealType.h"

namespace Mod::Extension
{
namespace
{
using API::EError;
using API::FNativeAccess;

using FNativeNext = TFunction<uint32(const void*, uint32, void*, uint32&)>;
TMap<uint64, TSharedRef<FNativeNext>> Continuations;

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

/// Binds one reflected field to its byte range in the native payload.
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

/// Owns marshaling state for one subscription across dispatch frames.
struct FNativeExtension::FCallback
{
	UMF_ExtensionCallbackV0 Function = nullptr;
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
	EError Invoke(UObject& Source, const T& Value, UMF_ExtensionReplyV0& Reply, T& Output,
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
		const uint64 NextToken = NextCall ? AllocateToken() : 0;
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
					                                 return EncodeStatus(EError::InvalidArgument);
				                                 }
				                                 const auto Result = (*NextCall)(MoveTemp(NextInput));
				                                 Committed = Result.bCommitted ? 1 : 0;
				                                 return Result.Error != EError::None ||
				                                                Pack(Result.Value, ObjectContext, Lifetime,
				                                                     static_cast<uint8*>(Out))
				                                            ? EncodeStatus(Result.Error)
				                                            : EncodeStatus(EError::ObjectUnavailable);
			                                 }));
		}
		Reply = {sizeof(UMF_ExtensionReplyV0), UMF_ExtensionContinue, 0, 0, Size, OutputBytes};
		uint32 Code = UMF_ExtensionCallbackFailed;
#if !PLATFORM_EXCEPTIONS_DISABLED
		try
		{
#endif
			const UMF_ExtensionCallV0 Call{
			    sizeof(UMF_ExtensionCallV0), Size, Session, ObjectContext, SourceObject, NextToken, Input};
			Code = Function(User, &Call, &Reply);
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

uint32 FNativeExtension::Add(const UMF_ExtensionRegistrationV0& Registration, uint64& Token)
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
	    Registration.Operations > 31 || !Registration.Callback ||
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
	if (!CopyOrder(Registration.Before, Registration.BeforeCount, Handler.Order.Before) ||
	    !CopyOrder(Registration.After, Registration.AfterCount, Handler.Order.After))
	{
		return UMF_ExtensionInvalid;
	}
	const auto Callback = MakeShared<FCallback>();
	Callback->Function = Registration.Callback;
	Callback->User = Registration.User;
	Callback->Session = SessionId;
	Callback->World = State;
	Callback->OwnerKey = FObjectKey(Instance);
	Callback->Type = Definition.Payload;
	Callback->SourceTypeId = Definition.SourceTypeId;
	Callback->SourceTypeSignature = Definition.SourceTypeSignature;
	if (Registration.SourceTypeId)
	{
		FString TypeId;
		if (!ReadString(Registration.SourceTypeId, 128, TypeId) || !State->APIRegistry)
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
		if (!State->APIRegistry || !State->HasCurrentAPIRegistry())
		{
			return UMF_ExtensionUnavailable;
		}
		const auto Caller = State->FindOrCreateAPICaller(Callback->OwnerKey, Instance->GetModId());
		if (!Caller.IsSuccess())
		{
			return EncodeStatus(Caller.GetError());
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
				UMF_ExtensionReplyV0 Reply{};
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
				UMF_ExtensionReplyV0 Reply{};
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
				UMF_ExtensionReplyV0 Reply{};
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
	const uint64 IdToken = AllocateToken();
	if (!IdToken)
	{
		return UMF_ExtensionInvalid;
	}
	const auto Result = Extensions->Register(*Instance, ChannelId, Signature, MoveTemp(Handler));
	if (!Result.IsSuccess())
	{
		return EncodeStatus(Result.GetError());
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
                                                       const UMF_ExtensionRegistrationV0* Registration, uint64_t* Token)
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
	const auto State = FindSession(Session);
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
	const auto State = FindSession(Session);
	return State ? State->Remove(Token) : UMF_ExtensionExpired;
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

} // namespace Mod::Extension
