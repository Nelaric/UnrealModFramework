// Copyright (c) 2026 Nelaric Contributors
// Bind one approved receiver to the existing typed channel. Only projected values cross ModEnv.
#include "ModEnvironmentObjects.h"
#include "ModEnvironmentAssets.h"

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

/** @brief Owns marshaling state for one subscription across dispatch frames.
 * Stable channel registration. The World
 * and the instance can be retired
 * before a stale snapshot dies.
 */
struct FEnvironmentCallback
{
	Env::FCallbackDesc Incoming;
	EOperation Allowed = EOperation::None;
	/** @brief Nonzero for a manually subscribed WASM event. Never supplied to
	 * automatic receivers.
	 */
	uint32 DelegateId = 0;
	/** @brief A manual registration is owned by its channel, including while
	 * publication is pending.
	 */
	FSubscription Registration;
	TWeakPtr<FModObjectAccess> Access;
	TWeakPtr<const Env::FEventSubscription> Receipt;
	TWeakPtr<FModProgram> Host;
	uint64 InstanceId = 0;
	TWeakObjectPtr<UObject> Owner;
	FPayloadType Type;
	FName SourceTypeId;
	FString SourceTypeSignature;
	uint64 BoundContext = 0;
	uint64 BoundObject = 0;
	TWeakPtr<FModExtensionWorld> World;
	FObjectKey OwnerKey;
	TWeakObjectPtr<UScriptStruct> Struct;
	TArray<FWireField> Fields;
	uint32 Size = 0;

	~FEnvironmentCallback()
	{
		// A rejected snapshot drops the adapter even if registration initially succeeded.
		if (const auto Table = Access.Pin())
		{
			Table->ForgetEvent(Registration, DelegateId);
		}
	}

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

	template <class T> bool Unpack(const uint8* In, FModCallFrame& Frame, T& Out) const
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
			if (auto* Asset = Frame.Receiver.Assets ? Frame.Receiver.Assets->Find(Token) : nullptr)
			{
				Token = Frame.BorrowAsset(*Asset, Type.TypeId);
			}
			auto Binding = FNativeAccess::ResolveObject(Frame.Context, Token, Type.TypeId, *Type.Signature);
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
	EError Dispatch(UObject& Source, const T& Value, TOptional<T>& Replacement, bool& bCancel,
	                const TNext<T>* NextCall = nullptr, TCoreResult<T>* Downstream = nullptr) const
	{
		const auto State = World.Pin();
		const auto Program = Host.Pin();
		auto* Instance = Owner.Get();
		auto* Current = State ? State->World.Get() : nullptr;
		if (!Program || !Instance || !Current || !State->Owns(*Instance) || Source.GetWorld() != Current ||
		    State->Phase != FModExtensionWorld::EPhase::Ready || !IsValid(&Source) || Current->bIsTearingDown)
		{
			return EError::BindingExpired;
		}
		const auto* Receiver = State->FindReceiver(*Instance);
		if (!Receiver || Receiver->Info.InstanceId != InstanceId)
		{
			return EError::BindingExpired;
		}

		// Cancellation can leave a stale snapshot. Pin only this registration,
		// never a table entry that a nested dispatch might replace or relocate.
		const auto Subscription = Receipt.Pin();
		if (Registration.Serial && !Subscription)
		{
			return EError::None;
		}

		TArray<uint8> Input;
		Input.SetNumZeroed(static_cast<int32>(Size));
		const Env::FCall Call{Incoming.OperationId, Incoming.SignatureId, Incoming.Stage, Input};
		FModCallFrame Frame{*Receiver, State.Get(), &Source, Call, {}};
		Frame.Subscription = Subscription.Get();
		const TSharedRef<const uint8> Lifetime = MakeShared<uint8>(0);
		if (Type.IsObject() || !SourceTypeId.IsNone())
		{
			const auto* Caller = State->Callers.Find(OwnerKey);
			if (!Caller || !State->APIRegistry || !State->HasCurrentAPIRegistry())
			{
				return EError::BindingExpired;
			}
			const auto Open = FNativeAccess::Open(*State->APIRegistry, *Caller, false);
			if (!Open.IsSuccess())
			{
				return Open.GetError();
			}
			Frame.Context = Open.GetValue().Context;
			if (!SourceTypeId.IsNone())
			{
				// Preserve a bound alias's read-only and caller restrictions in the borrowed view.
				auto View = BoundContext ? FNativeAccess::ResolveObject(BoundContext, BoundObject, SourceTypeId,
				                                                        *SourceTypeSignature)
				                         : State->APIRegistry->BindWorldObject(*Caller, Source, SourceTypeId,
				                                                               *SourceTypeSignature, false);
				if (!View.IsSuccess())
				{
					return View.GetError();
				}
				auto Borrow = View.GetValue().Borrow(Lifetime);
				if (!Borrow.IsSuccess())
				{
					return Borrow.GetError();
				}
				auto Published = FNativeAccess::Publish(Frame.Context, MoveTemp(Borrow.GetValue()));
				if (!Published.IsSuccess())
				{
					return Published.GetError();
				}
				Frame.Target = Published.GetValue();
			}
		}
		if (!Pack(Value, Frame.Context, Lifetime, Input.GetData()))
		{
			return EError::InvalidArgument;
		}

		if (NextCall)
		{
			// Every backend forwards the projected input it wants the next handler to see.
			Frame.Continue = [&](TConstArrayView<uint8> Bytes, TArray<uint8>& Output, FString& Error)
			{
				T Argument{};
				if (Bytes.Num() != static_cast<int32>(Size) || !Unpack(Bytes.GetData(), Frame, Argument))
				{
					Error = TEXT("Invalid projected Next input.");
					return false;
				}
				*Downstream = (*NextCall)(MoveTemp(Argument));
				Output.SetNumZeroed(static_cast<int32>(Size));
				if (Downstream->Error != EError::None ||
				    !Pack(Downstream->Value, Frame.Context, Lifetime, Output.GetData()))
				{
					Output.Reset();
					Error = TEXT("Downstream Hook failed or its result expired.");
					return false;
				}
				return true;
			};
		}

		Env::FReply Reply;
		FString Error;
		if (!Program->Dispatch(Frame, Reply, Error))
		{
			UE_LOG(LogModExtensionWorld, Warning, TEXT("%s / %s: %s"), *Receiver->Info.Class.ClassId,
			       *Incoming.OperationId, *Error);
			return EError::CallbackFailed;
		}
		// Reentrant shutdown can stop a World before the channel drains and deactivates its scope.
		if (Subscription && (State->Phase != FModExtensionWorld::EPhase::Ready || !State->World.IsValid() ||
		                     Current->bIsTearingDown || !Frame.Source.IsValid() || Frame.Source->GetWorld() != Current))
		{
			return EError::BindingExpired;
		}
		if (Reply.Action == Env::ECallbackAction::Continue)
		{
			return Reply.Output.IsEmpty() ? EError::None : EError::InvalidArgument;
		}
		const bool bAuthorized =
		    (Reply.Action == Env::ECallbackAction::Cancel && EnumHasAnyFlags(Allowed, EOperation::Cancel)) ||
		    (Reply.Action == Env::ECallbackAction::Replace &&
		     EnumHasAnyFlags(Allowed, EOperation::ModifyInputs | EOperation::ModifyResult | EOperation::Wrap));
		if (!bAuthorized || Reply.Output.Num() != static_cast<int32>(Size))
		{
			return EError::InvalidArgument;
		}
		T Output{};
		if (!Unpack(Reply.Output.GetData(), Frame, Output))
		{
			return EError::InvalidArgument;
		}
		Replacement.Emplace(MoveTemp(Output));
		bCancel = Reply.Action == Env::ECallbackAction::Cancel;
		return EError::None;
	}

	/// Install the same typed channel wrappers for all registered executors.
	template <class T> void Install(FHandler& Handler, const TSharedRef<FEnvironmentCallback>& Self)
	{
		if constexpr (!std::is_same_v<T, FPayload>)
		{
			Size = WireSize<T>();
		}
		THandlerCalls<T, UObject&> Calls;
		if (Handler.Stage == EStage::Event)
		{
			Calls.Event = [Self](UObject& Source, T Value)
			{
				TOptional<T> Replacement;
				bool bCancel = false;
				const auto Error = Self->Dispatch(Source, Value, Replacement, bCancel);
				return Replacement ? EError::InvalidArgument : Error;
			};
		}
		else if (Handler.Stage == EStage::On)
		{
			Calls.Wrap = [Self](UObject& Source, T Value, const TNext<T>& Next)
			{
				TCoreResult<T> Result;
				TOptional<T> Replacement;
				bool bCancel = false;
				const EError Error = Self->Dispatch(Source, Value, Replacement, bCancel, &Next, &Result);
				if (Error != EError::None || bCancel)
				{
					Result.Error = bCancel ? EError::InvalidArgument : Error;
				}
				else if (Replacement && Result.Error == EError::None)
				{
					Result.Value = MoveTemp(*Replacement);
				}
				return Result;
			};
		}
		else
		{
			Calls.Hook = [Self](UObject& Source, T Value)
			{
				THookDecision<T> Decision;
				Decision.Error = Self->Dispatch(Source, Value, Decision.Value, Decision.bCancel);
				return Decision;
			};
		}
		Handler.SetSourceCalls(MoveTemp(Calls));
	}
};
} // namespace Mod::Extension

bool FModExtensionWorld::RegisterCallback(FMod& Mod, const Mod::Extension::FModReceiver& Receiver,
                                          const Mod::Env::FCallbackDesc& Callback, FString& Error,
                                          Mod::Extension::FModEventRequest* Event)
{
	using namespace Mod::Extension;
	const uint32 DelegateId = Event ? Event->DelegateId : 0;
	const FName Id(*Callback.OperationId);
	const auto Stage = ChannelStage(DelegateId ? FString(TEXT("Event")) : Callback.Stage);
	const auto* Definition = FindDefinition(Id);
	UObject* Owner = Receiver.Owner.Get();
	auto* Current = World.Get();
	auto* Extensions = Current ? Current->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	Error = Mod.Package->ModId + TEXT("/") + Receiver.Info.Class.ClassId + TEXT(": failed to bind ") +
	        Callback.OperationId + TEXT("/") + Callback.Stage;
	if (!Stage || !Definition || Definition->Signature != Callback.SignatureId || !Extensions || !Owner ||
	    !HasCurrentAPIRegistry() || !APIRegistry)
	{
		return false;
	}

	if (Event)
	{
		const TCHAR* DeliveryStage = DelegateId ? TEXT("Delegate") : TEXT("Event");
		const bool bValidDelivery = (DelegateId != 0) != bool(Event->Deliver);
		if (!Receiver.Access || !EnvironmentFrame || &EnvironmentFrame->Receiver != &Receiver ||
		    Definition->Kind != EKind::Event || !Callback.Stage.Equals(DeliveryStage, ESearchCase::CaseSensitive) ||
		    !bValidDelivery)
		{
			return false;
		}
	}
	FHandler Handler = Event ? MoveTemp(Event->Handler) : FHandler{};
	if (!Event)
	{
		Handler.Order = {Callback.Order.Priority, Callback.Order.Before, Callback.Order.After};
	}
	// Key is stable across launches. Never use an allocation serial or executor
	// order to break ties between implementations of the same SDK parent.
	if (!Event || DelegateId)
	{
		const FString& ClassId = Receiver.Info.Class.ClassId;
		const FString Key =
		    DelegateId ? FString::Printf(TEXT("delegate/%u/%s"), DelegateId, *ClassId) : TEXT("auto/") + ClassId;
		Handler.Key = FName(*(Key.Len() < NAME_SIZE ? Key : Mod::Loader::HashPackagePlan(Key)));
		Handler.Target = Owner;
	}
	Handler.Stage = *Stage;
	Handler.Operations = *Stage == EStage::On ? EOperation::Wrap : EOperation::None;
	if (!Event)
	{
		// The executor checks the actual SDK options. The host independently
		// limits every requested action to the published and granted subset.
		const auto Allow = [&](EOperation Operation, FName Permission)
		{
			if (EnumHasAnyFlags(Definition->Operations, Operation) && HasGrant(Mod.Package->ModId, Permission))
			{
				Handler.Operations |= Operation;
			}
		};
		if (*Stage == EStage::Pre)
		{
			Allow(EOperation::ModifyInputs, Definition->ModifyInputsPermission);
			Allow(EOperation::Cancel, Definition->CancelPermission);
		}
		else if (*Stage == EStage::Post)
		{
			Allow(EOperation::ModifyResult, Definition->ModifyResultPermission);
		}
	}

	const auto Adapter = MakeShared<FEnvironmentCallback>();
	Adapter->Incoming = Callback;
	Adapter->Allowed = Handler.Operations;
	Adapter->DelegateId = DelegateId;
	Adapter->Host = Mod.Program;
	Adapter->InstanceId = Receiver.Info.InstanceId;
	Adapter->Owner = Owner;
	Adapter->OwnerKey = FObjectKey(Owner);
	Adapter->World = AsShared();
	Adapter->Type = Definition->Payload;
	Adapter->SourceTypeId = Definition->SourceTypeId;
	Adapter->SourceTypeSignature = Definition->SourceTypeSignature;
	const FName Parent(*Receiver.Info.Class.ParentTypeId);
	if (Event)
	{
		Adapter->BoundContext = Event->BoundContext;
		Adapter->BoundObject = Event->BoundObject;
		if (!Event->SourceType.IsNone())
		{
			Adapter->SourceTypeId = Event->SourceType;
			Adapter->SourceTypeSignature = Event->SourceSignature;
		}
	}
	else if (Receiver.Info.Class.Scope == Mod::Env::EScope::World && Parent != Definition->SourceTypeId &&
	         !(Definition->SourceTypeId.IsNone() && Parent == FName(*Definition->NativeSourceClass.ToString())))
	{
		if (!RestrictInheritedSource(*Definition, Parent, Adapter->SourceTypeSignature, Handler))
		{
			return false;
		}
		Adapter->SourceTypeId = Parent;
	}
	if (!Adapter->SourceTypeId.IsNone() && !FindOrCreateAPICaller(Adapter->OwnerKey, Mod.Package->ModId).IsSuccess())
	{
		return false;
	}
	if (Definition->Payload.IsStruct())
	{
		auto* Type = Cast<UScriptStruct>(Definition->Payload.Struct.ResolveObject());
		if (!Type || !MakeFields(*Type, 0, Adapter->Fields, Adapter->Size))
		{
			return false;
		}
		Adapter->Struct = Type;
	}
	else if (Definition->Payload.IsObject())
	{
		Adapter->Size = sizeof(uint64);
	}
	else if (Definition->Payload.NativeCallSize > 0)
	{
		Adapter->Size = Definition->Payload.NativeCallSize;
	}
	switch (Definition->Scalar)
	{
	case EScalar::Float:
		Adapter->Install<float>(Handler, Adapter);
		break;
	case EScalar::Double:
		Adapter->Install<double>(Handler, Adapter);
		break;
	case EScalar::Int32:
		Adapter->Install<int32>(Handler, Adapter);
		break;
	case EScalar::Int64:
		Adapter->Install<int64>(Handler, Adapter);
		break;
	case EScalar::Bool:
		Adapter->Install<bool>(Handler, Adapter);
		break;
	case EScalar::Byte:
		Adapter->Install<uint8>(Handler, Adapter);
		break;
	case EScalar::Projected:
		if (!Adapter->Size || Adapter->Size > 1024 * 1024)
		{
			return false;
		}
		Adapter->Install<FPayload>(Handler, Adapter);
		break;
	}
	if (DelegateId && Event->Width != Adapter->Size)
	{
		return false;
	}
	const auto Target = Handler.Target;
	const auto Result = Extensions->RegisterOwned(*Owner, Id, Callback.SignatureId, MoveTemp(Handler));
	if (!Result.IsSuccess())
	{
		if (Event)
		{
			Event->Status = Result.GetError();
		}
		return false;
	}
	if (Event)
	{
		const auto& Token = Result.GetValue();
		const auto EventKey = FModObjectAccess::EventKey(Token, DelegateId);
		auto& Table = Receiver.Access->Subscriptions;
		if (Token.Generation != WorldId || !Target.IsValid() || Table.Contains(EventKey) ||
		    (Phase != EPhase::Ready && Phase != EPhase::Preparing))
		{
			Extensions->UnregisterOwned(*Owner, Token, Target.Get());
			return false;
		}
		auto Binding = MakeShared<Mod::Env::FEventSubscription>();
		Binding->InstanceId = Receiver.Info.InstanceId;
		Binding->WorldId = Token.Generation;
		Binding->Serial = Token.Serial;
		Binding->Callback = Callback;
		Binding->DelegateId = DelegateId;
		Binding->Deliver = MoveTemp(Event->Deliver);
		Table.Add(EventKey, FModObjectAccess::FRegisteredEvent{Token, Target, Binding});
		Adapter->Registration = Token;
		Adapter->Access = Receiver.Access;
		Adapter->Receipt = Binding;
		Event->Receipt = Binding;
		Event->Token = Token;
		Event->Status = Mod::API::EError::None;
	}
	Error.Reset();
	return true;
}
