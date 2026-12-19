// Copyright (c) 2026 Nelaric Contributors
// Generated Blueprint nodes expand to these stable entry points. Only ModEnv can open a request.
#include "ModServiceLibrary.h"

#include "ModSdkBindings.h"
#include "ModSdkCallFrame.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"

namespace Mod::Env
{
namespace
{
using FResponseKey = TPair<FObjectKey, uint64>;
TMap<FResponseKey, TStrongObjectPtr<UModServiceRequest>> Responses;

UObject* CurrentServiceOwner()
{
	return IsInGameThread() && Private::ActiveSdkCall ? Private::ActiveSdkCall->Owner : nullptr;
}

bool SubmitService(const FString& Service, const FString& Method, const FString& Signature,
                   const FModServiceBuffer& Arguments, TArray<uint8>& Output)
{
	auto* Owner = CurrentServiceOwner();
	if (!IsCurrentOwner(Owner) || !Arguments.bValid || Arguments.Bytes.Num() > 1024 * 1024)
	{
		return false;
	}
	FReply Reply;
	FString Error;
	FServiceMessage Message{EServiceOperation::Invoke, Method, 0};
	Message.Target.Value = Arguments.Target.Registration;
	auto& Context = Private::ActiveSdkCall->Context;
	const TGuardValue<Private::FSdkCallFrame*> Suspend(Private::ActiveSdkCall, nullptr);
	if (!Context.Invoke({Service, Signature, TEXT("Service"), Arguments.Bytes, nullptr, &Message}, Reply, Error))
	{
		return false;
	}
	Output = MoveTemp(Reply.Output);
	return true;
}

bool SkipField(const FString& Type, const TArray<uint8>& Bytes, int32& Offset)
{
	uint32 Size = 0;
	if (Type == TEXT("string"))
	{
		if (Bytes.Num() - Offset < 4)
		{
			return false;
		}
		FMemory::Memcpy(&Size, Bytes.GetData() + Offset, 4);
		Offset += 4;
	}
	else if (Type == TEXT("bool") || Type.EndsWith(TEXT("int8")))
		Size = 1;
	else if (Type.EndsWith(TEXT("int16")))
		Size = 2;
	else if (Type == TEXT("float") || Type.EndsWith(TEXT("int32")))
		Size = 4;
	else if (Type == TEXT("double") || Type.EndsWith(TEXT("int64")) || Type.StartsWith(TEXT("object:")))
		Size = 8;
	else
		return false;
	if (Size > uint32(Bytes.Num() - Offset))
	{
		return false;
	}
	Offset += int32(Size);
	return true;
}
} // namespace

bool DeliverServiceResult(UObject& Receiver, const FCall& Call)
{
	TStrongObjectPtr<UModServiceRequest> Proxy;
	if (!Call.Service || !IsCurrentOwner(&Receiver) ||
	    !Responses.RemoveAndCopyValue({FObjectKey(&Receiver), Call.Service->Ticket}, Proxy) || !Proxy.IsValid())
	{
		return false;
	}
	FModServiceBuffer Payload;
	Payload.bValid = Call.Service->Operation == EServiceOperation::Result;
	Payload.Bytes.Append(Call.Input.GetData(), Call.Input.Num());
	(Payload.bValid ? Proxy->Completed : Proxy->Failed).Broadcast(Payload);
	return true;
}

void ReleaseServiceResults(UObject& Receiver)
{
	for (auto It = Responses.CreateIterator(); It; ++It)
	{
		if (It.Key().Key == FObjectKey(&Receiver))
		{
			It.RemoveCurrent();
		}
	}
}
} // namespace Mod::Env

UModServiceRequest* UModServiceRequest::BeginService(const FString& Service, const FString& Method,
                                                     const FString& Signature, const FModServiceBuffer& Arguments)
{
	auto* Owner = Mod::Env::CurrentServiceOwner();
	if (!IsValid(Owner))
	{
		return nullptr;
	}
	auto* Request = NewObject<UModServiceRequest>(Owner, NAME_None, RF_StrongRefOnFrame);
	Request->Receiver = Owner;
	Request->NameId = Service;
	Request->MethodId = Method;
	Request->SignatureId = Signature;
	Request->Input = Arguments;
	return Request;
}

void UModServiceRequest::Activate()
{
	using namespace Mod::Env;
	UObject* Owner = Receiver.Get();
	if (!IsCurrentOwner(Owner))
	{
		return;
	}
	Receiver.Reset();
	TArray<uint8> Output;
	if (SubmitService(NameId, MethodId, SignatureId, Input, Output) && FArguments::Read(Output, Ticket) && Ticket)
	{
		Responses.Add({FObjectKey(Owner), Ticket}, TStrongObjectPtr<UModServiceRequest>(this));
		Input = {};
		return;
	}
	FModServiceBuffer Payload;
	Payload.bValid = false;
	Failed.Broadcast(Payload);
}

bool UModServiceRequest::Cancel()
{
	using namespace Mod::Env;
	UObject* Owner = GetOuter();
	if (!Ticket || !IsCurrentOwner(Owner) || !Responses.Contains({FObjectKey(Owner), Ticket}))
	{
		return false;
	}
	const FServiceMessage Message{EServiceOperation::Cancel, {}, Ticket};
	Mod::Env::FReply Result;
	FString Error;
	return Mod::Env::Private::ActiveSdkCall->Context.Invoke(
	    {TEXT("Service"), TEXT("umf.sdk.v1"), TEXT("Service"), {}, nullptr, &Message}, Result, Error);
}

bool UModServiceLibrary::WithdrawService(const FString& Service)
{
	using namespace Mod::Env;
	if (!IsCurrentOwner(CurrentServiceOwner()))
	{
		return false;
	}
	const FServiceMessage Message{EServiceOperation::Withdraw, {}, 0};
	Mod::Env::FReply Result;
	FString Error;
	return Mod::Env::Private::ActiveSdkCall->Context.Invoke(
	    {Service, TEXT("umf.sdk.v1"), TEXT("Service"), {}, nullptr, &Message}, Result, Error);
}

UModServiceCompletion* UModServiceLibrary::GetServiceCompletion()
{
	using namespace Mod::Env;
	auto* Owner = CurrentServiceOwner();
	if (!IsCurrentOwner(Owner))
	{
		return nullptr;
	}
	const auto* Message = Mod::Env::Private::ActiveSdkCall->Incoming.Service;
	if (!Message || !Message->Respond || !Message->Interface || !Message->Ticket)
	{
		return nullptr;
	}
	const auto* Method = Message->Interface->FindMethod(Message->Method);
	if (!Method || !Method->bAsync)
	{
		return nullptr;
	}
	auto* Reply = NewObject<UModServiceCompletion>(Owner);
	Reply->Respond = Message->Respond;
	if (Method->Result != TEXT("void"))
	{
		Reply->Encode = [Schema = Message->Interface, Type = Method->Result](const FProperty& Property, void* Address,
		                                                                     TArray<uint8>& Bytes)
		{
			int32 Offset = 0;
			return ServiceValue(Property, Address, Type, *Schema, Bytes, Offset, false);
		};
	}
	return Reply;
}

bool UModServiceCompletion::CompleteWithoutValue()
{
	return !Encode && Respond && Respond(false, {});
}

bool UModServiceCompletion::Fail()
{
	return Respond && Respond(true, {});
}

DEFINE_FUNCTION(UModServiceCompletion::execComplete)
{
	Stack.MostRecentProperty = nullptr;
	Stack.StepCompiledIn<FProperty>(nullptr);
	P_FINISH;
	P_NATIVE_BEGIN;
	TArray<uint8> Bytes;
	*static_cast<bool*>(RESULT_PARAM) =
	    P_THIS->Respond && P_THIS->Encode && Stack.MostRecentProperty &&
	    P_THIS->Encode(*Stack.MostRecentProperty, Stack.MostRecentPropertyAddress, Bytes) &&
	    P_THIS->Respond(false, Bytes);
	P_NATIVE_END;
}

bool UModServiceLibrary::ResolveService(const FString& Service, const FString& Signature, FModServiceHandle& Handle)
{
	using namespace Mod::Env;
	Handle = {};
	if (!IsCurrentOwner(CurrentServiceOwner()))
	{
		return false;
	}
	const FServiceMessage Message{EServiceOperation::Acquire, {}, 0};
	Mod::Env::FReply Result;
	FString Error;
	return Mod::Env::Private::ActiveSdkCall->Context.Invoke(
	           {Service, Signature, TEXT("Service"), {}, nullptr, &Message}, Result, Error) &&
	       FArguments::Read(Result.Output, Handle.Registration) && Handle.Registration != 0;
}

FModServiceBuffer UModServiceLibrary::BeginArguments(FModServiceHandle Handle, bool bBound)
{
	FModServiceBuffer Result;
	if (bBound)
	{
		Result.Target = Handle;
		Result.bValid = Handle.Registration != 0;
	}
	return Result;
}

DEFINE_FUNCTION(UModServiceLibrary::execAppendValue)
{
	P_GET_STRUCT_REF(FModServiceBuffer, Arguments);
	P_GET_PROPERTY(FStrProperty, Type);
	Stack.MostRecentProperty = nullptr;
	Stack.StepCompiledIn<FProperty>(nullptr);
	P_FINISH;
	P_NATIVE_BEGIN;
	auto& Output = *static_cast<FModServiceBuffer*>(RESULT_PARAM);
	Output = Arguments;
	int32 Offset = Output.Bytes.Num();
	Output.bValid = Output.bValid && Stack.MostRecentProperty &&
	                Mod::Env::ServiceValue(*Stack.MostRecentProperty, Stack.MostRecentPropertyAddress, Type, {},
	                                       Output.Bytes, Offset, false);
	P_NATIVE_END;
}

DEFINE_FUNCTION(UModServiceLibrary::execReadValue)
{
	P_GET_STRUCT_REF(FModServiceBuffer, Payload);
	P_GET_PROPERTY(FStrProperty, Layout);
	P_GET_PROPERTY(FIntProperty, Index);
	Stack.MostRecentProperty = nullptr;
	Stack.StepCompiledIn<FProperty>(nullptr);
	P_FINISH;
	P_NATIVE_BEGIN;
	auto* Property = Stack.MostRecentProperty;
	void* Address = Stack.MostRecentPropertyAddress;
	if (Property && Address)
	{
		Property->ClearValue(Address);
		TArray<FString> Fields;
		Layout.ParseIntoArray(Fields, TEXT("|"));
		int32 Offset = 0;
		bool bValid = Payload.bValid && Fields.IsValidIndex(Index);
		for (int32 Before = 0; bValid && Before < Index; ++Before)
		{
			bValid = Mod::Env::SkipField(Fields[Before], Payload.Bytes, Offset);
		}
		if (bValid)
		{
			Mod::Env::ServiceValue(*Property, Address, Fields[Index], {}, Payload.Bytes, Offset, true);
		}
	}
	P_NATIVE_END;
}

bool UModServiceLibrary::InvokeService(const FString& Service, const FString& Method, const FString& Signature,
                                       const FModServiceBuffer& Arguments, FModServiceBuffer& Payload)
{
	Payload = {};
	Payload.bValid = Mod::Env::SubmitService(Service, Method, Signature, Arguments, Payload.Bytes);
	return Payload.bValid;
}

// Wildcard pin entry points are invoked only through their VM thunks.
bool UModServiceCompletion::Complete(const int32&)
{
	return false;
}
FModServiceBuffer UModServiceLibrary::AppendValue(const FModServiceBuffer&, const FString&, const int32&)
{
	return {};
}
void UModServiceLibrary::ReadValue(const FModServiceBuffer&, const FString&, int32, int32&)
{
}
