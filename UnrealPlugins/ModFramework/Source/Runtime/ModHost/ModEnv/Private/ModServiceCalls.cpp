// Copyright (c) 2026 Nelaric Contributors
// Synchronous call frames never survive a service request. Async replies carry only copied values and a ticket.
#include "ModServiceDirectory.h"

#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "ModAPINative.h"
#include "ModEnvironmentAssets.h"
#include "ModEnvironmentObjects.h"
#include "ModExtensionWorld.h"
#include "ModGameInstanceSession.h"
#include "ModServiceContract.h"
#include "ModSdkBindings.h"

namespace Mod::Extension
{
namespace
{
using Env::EServiceOperation;
constexpr int32 MaxPending = 4096;
constexpr int64 MaxQueuedBytes = 16 * 1024 * 1024;

bool IsCallable(const FModExtensionWorld& World)
{
	return World.World.IsValid() && !World.World->bIsTearingDown && World.HasCurrentAPIRegistry() &&
	       (World.Phase == FModExtensionWorld::EPhase::Ready ||
	        (World.Phase == FModExtensionWorld::EPhase::Preparing && World.bBindingServices));
}

bool OpenFrameContext(FModCallFrame& Frame)
{
	if (!Frame.State || !Frame.Receiver.Access || !Frame.State->APIRegistry || !IsCallable(*Frame.State))
	{
		return false;
	}
	if (Frame.Context)
	{
		return true;
	}
	const FObjectKey Owner(Frame.Receiver.Owner.Get());
	const int32* Index = Frame.State->Instances.Find(Owner);
	if (!Index)
	{
		return false;
	}
	const auto Caller = Frame.State->FindOrCreateAPICaller(Owner, Frame.State->Mods[*Index].Package->ModId);
	if (!Caller.IsSuccess())
	{
		return false;
	}
	const auto Context = API::FNativeAccess::Open(*Frame.State->APIRegistry, *Caller.GetValue(), false);
	if (!Context.IsSuccess())
	{
		return false;
	}
	Frame.Context = Context.GetValue().Context;
	return true;
}
} // namespace

bool FServiceDirectory::Borrow(FModCallFrame& Source, FModCallFrame& Destination, const FString& Type, uint64& Token)
{
	if (Source.State != Destination.State || !Source.Receiver.Access || !OpenFrameContext(Destination))
	{
		return false;
	}
	if (auto* Asset = Source.Receiver.Assets ? Source.Receiver.Assets->Find(Token) : nullptr)
	{
		Token = Destination.BorrowAsset(*Asset, FName(*Type, FNAME_Find));
		return Token != 0;
	}
	if (!Destination.BorrowLifetime)
	{
		Destination.BorrowLifetime = MakeShared<uint8>(0);
	}
	const uint64 From = Source.Receiver.Access->FindContext(Source, Token);
	const auto View =
	    API::FNativeAccess::BorrowForService(From, Token, Destination.Context, Type, Destination.BorrowLifetime);
	if (!View.IsSuccess())
	{
		return false;
	}
	Token = View.GetValue();
	return true;
}

bool FServiceDirectory::InvokeObject(const Loader::FServiceDependency& Need, FModCallFrame& Frame,
                                     const Env::FCall& Call, Env::FReply& Reply, FString& Error)
{
	auto* World = Frame.State;
	Error = TEXT("Unavailable game service or undeclared operation: ") + Call.OperationId;
	if (!World || !OpenFrameContext(Frame))
	{
		return false;
	}
	const FObjectKey Key(Frame.Receiver.Owner.Get());
	const auto* Index = World->Instances.Find(Key);
	const auto* Provider = World->Services.Find(Need.Id);
	const auto* Caller = World->Callers.Find(Key);
	if (!Index || !Provider || !Caller || !World->IsServiceAvailable(Need, World->Mods[*Index].Package->ModId))
	{
		return false;
	}
	const auto* Type = World->APIRegistry->FindServiceType(Need.TypeId, *Need.Signature);
	const auto* Catalog = Env::GetGameCatalog();
	const auto* Interface = Catalog ? Catalog->Services.Find(Need.TypeId.ToString()) : nullptr;
	const auto* Method = Interface ? Interface->FindMethod(Call.Service->Method) : nullptr;
	if (!Type || !Method ||
	    !Type->APIs.ContainsByPredicate(
	        [&](const API::FAPIDescriptor& API)
	        {
		        return Method->Id.Equals(API.ExportId, ESearchCase::CaseSensitive) &&
		               Call.SignatureId.Equals(API.Signature, ESearchCase::CaseSensitive);
	        }))
	{
		return false;
	}
	auto Bound = World->APIRegistry->BindService(Need.Id, Need.TypeId, *Need.Signature, *Caller);
	if (!Bound.IsSuccess())
	{
		return false;
	}
	auto Token = API::FNativeAccess::Publish(Frame.Context, MoveTemp(Bound.GetValue()));
	if (!Token.IsSuccess())
	{
		return false;
	}
	auto ContextFor = [&](uint64 Input) { return Frame.Receiver.Access->FindContext(Frame, Input); };
	auto AssetFor = [&](uint64 Id) { return Frame.Receiver.Assets ? Frame.Receiver.Assets->Find(Id) : nullptr; };
	if (API::FNativeAccess::InvokeProjected(Frame.Context, Token.GetValue(), Method->Id, Call.SignatureId, Call.Input,
	                                        ContextFor, Reply.Output, AssetFor) != API::EError::None)
	{
		return false;
	}
	Error.Reset();
	return true;
}

bool FServiceDirectory::Invoke(const Loader::FMountedPackage& Package, FModCallFrame& Frame, const Env::FCall& Call,
                               Env::FReply& Reply, FString& Error)
{
	const auto Pinned = Session.Pin();
	const auto& Message = *Call.Service;
	auto* World = Frame.State;
	Error = TEXT("Invalid service command or expired caller: ") + Call.OperationId;
	if (!Pinned || !IsValid(Frame.Receiver.Owner.Get()) ||
	    (World && (World->EnvironmentFrame != &Frame || World->Session.Get() != Pinned.Get() || !IsCallable(*World))) ||
	    Call.OperationId.Len() > 128 || Message.Method.Len() > 96)
	{
		return false;
	}
	if (Message.Operation == EServiceOperation::Complete || Message.Operation == EServiceOperation::Fail ||
	    Message.Operation == EServiceOperation::Cancel)
	{
		return Complete(Frame, Call, Error);
	}
	const uint64 WorldId = World ? World->WorldId : 0;
	const FName Name(*Call.OperationId, FNAME_Find);
	if (Name.IsNone() || Message.Ticket)
	{
		return false;
	}
	if (Message.Operation == EServiceOperation::Withdraw)
	{
		const uint64 Scope = Frame.Receiver.Info.Class.Scope == Env::EScope::GameInstance ? 0 : WorldId;
		const FKey Key(Scope, Name);
		const auto* Existing = Providers.Find(Key);
		if (!Existing || Existing->Instance != Frame.Receiver.Info.InstanceId || Existing->ModId != Package.ModId)
		{
			return false;
		}
		Retire(Scope, Existing);
		Providers.Remove(Key);
		Error.Reset();
		return true;
	}
	if (Message.Operation != EServiceOperation::Invoke && Message.Operation != EServiceOperation::Acquire)
	{
		return false;
	}

	const auto* Need = Package.Extensions.Services.FindByPredicate([&](const auto& Entry) { return Entry.Id == Name; });
	if (!Need)
	{
		Error = Package.ModId + TEXT(": undeclared service dependency: ") + Call.OperationId;
		return false;
	}
	const FKey Key(Need->bGameInstance ? 0 : WorldId, Name);
	const auto* Script = Providers.Find(Key);
	const auto* Object = World && !Need->bGameInstance ? World->Services.Find(Name) : nullptr;
	// A stored registration never bypasses a dependency, grant, scope or version check.
	if (Script ? !Available(*Need, Package.ModId, WorldId)
	           : !Object || !World->IsServiceAvailable(*Need, Package.ModId))
	{
		Error = TEXT("Unavailable or unauthorized service: ") + Call.OperationId;
		return false;
	}
	const auto Handle = Script ? Script->Handle : Object->Handle;
	if (!Handle.Value || (Message.Target.Value && Message.Target.Value != Handle.Value))
	{
		Error = TEXT("Expired service handle: ") + Call.OperationId;
		return false;
	}
	if (Message.Operation == EServiceOperation::Acquire)
	{
		if (!Call.SignatureId.Equals(Need->Signature, ESearchCase::CaseSensitive) || !Message.Method.IsEmpty() ||
		    !Call.Input.IsEmpty() || Message.Target.Value)
		{
			return false;
		}
		Reply.Output.Append(reinterpret_cast<const uint8*>(&Handle.Value), sizeof(Handle.Value));
		Error.Reset();
		return true;
	}
	if (!Script)
	{
		return InvokeObject(*Need, Frame, Call, Reply, Error);
	}
	// A reentrant service can revoke its own registration. Do not keep a pointer into the directory.
	const FEndpoint Endpoint = *Script;
	const auto Program = Endpoint.Program.Pin();
	const auto& Interface = *Endpoint.Interface;
	const auto* Method = Interface.FindMethod(Message.Method);
	if (!Method || !Program || !Method->Signature.Equals(Call.SignatureId, ESearchCase::CaseSensitive))
	{
		Error = TEXT("Service method signature mismatch: ") + Message.Method;
		return false;
	}
	if (Interface.bGameInterface)
	{
		const auto* Catalog = Env::GetGameCatalog();
		const auto* Operation = Catalog ? Catalog->Operations.Find(Method->Id) : nullptr;
		if (!World || !Operation ||
		    Operation->Permissions.ContainsByPredicate([&](const FString& Permission)
		                                               { return !World->HasGrant(Package.ModId, FName(*Permission)); }))
		{
			Error = TEXT("Missing game method permission: ") + Method->Name;
			return false;
		}
	}
	const bool bPersistent = Need->bGameInstance && Frame.Receiver.Info.Class.Scope == Env::EScope::GameInstance;
	// Neither endpoint of a session-only async request may acquire an implicit World.
	auto* DeliveryWorld = Method->bAsync && bPersistent ? nullptr : World;
	const auto* Target = Resolve(Endpoint, DeliveryWorld);
	if (!Target || (!bPersistent && !World))
	{
		return false;
	}
	TArray<uint8> Input;
	Input.Append(Call.Input.GetData(), Call.Input.Num());
	Env::FServiceMessage Delivery{EServiceOperation::Invoke, Method->Name, 0};
	Delivery.Interface = Endpoint.Interface;
	const Env::FCall Incoming{Interface.Name, Method->Signature, TEXT("Service"), Input, nullptr, &Delivery};
	FModCallFrame Inner{*Target, DeliveryWorld, {}, Incoming, {}};
	Inner.bServiceDelivery = true;
	if (!Env::Contract::Project(Interface, *Method, false, Input,
	                            [&](const FString& Type, uint64& Token) { return Borrow(Frame, Inner, Type, Token); }))
	{
		Error = TEXT("Invalid service arguments: ") + Method->Name;
		return false;
	}
	if (Method->bAsync)
	{
		const int32 Index =
		    Pinned->Packages.IndexOfByPredicate([&](const auto& Item) { return Item.Get() == &Package; });
		if (Index == INDEX_NONE || Pending.Num() >= MaxPending || NextTicket == MAX_uint64)
		{
			Error = TEXT("Service request limit reached.");
			return false;
		}
		FRequest Request;
		Request.Caller = {Package.ModId,
		                  Pinned->Mods[Index],
		                  Frame.Receiver.Owner.Get(),
		                  Frame.Receiver.Info.InstanceId,
		                  Endpoint.Interface,
		                  Endpoint.Permission,
		                  Endpoint.Version};
		Request.Provider = Endpoint;
		if (DeliveryWorld)
		{
			Request.World = DeliveryWorld->AsShared();
			Request.WorldId = DeliveryWorld->WorldId;
		}
		Request.Method = Method->Name;
		Request.Signature = Method->Signature;
		Delivery.Ticket = ++NextTicket;
		Pending.Add(Delivery.Ticket, MoveTemp(Request));
		Delivery.Respond = [Weak = Session, Ticket = Delivery.Ticket](bool bFailed, TConstArrayView<uint8> Bytes)
		{
			if (!IsInGameThread())
			{
				return false;
			}
			const auto Current = Weak.Pin();
			FString Failure;
			return Current && Current->Services && Current->Services->Finish(Ticket, bFailed, Bytes, Failure);
		};
	}
	Env::FReply Result;
	Error.Reset();
	if (!Program->Dispatch(Inner, Result, Error) || Result.Action != Env::ECallbackAction::Continue ||
	    !Providers.Contains(Key) || (World && !IsCallable(*World)) || (Method->bAsync && !Result.Output.IsEmpty()))
	{
		FRequest Removed;
		if (Delivery.Ticket && Pending.RemoveAndCopyValue(Delivery.Ticket, Removed))
		{
			QueuedBytes -= Removed.Bytes.Num();
			Completed.RemoveSingle(Delivery.Ticket);
		}
		if (Error.IsEmpty())
		{
			Error = TEXT("Service retired or returned an invalid result: ") + Method->Name;
		}
		return false;
	}
	if (Method->bAsync)
	{
		Reply.Output.Append(reinterpret_cast<const uint8*>(&Delivery.Ticket), sizeof(Delivery.Ticket));
		return true;
	}
	if (!Env::Contract::Project(Interface, *Method, true, Result.Output,
	                            [&](const FString& Type, uint64& Token) { return Borrow(Inner, Frame, Type, Token); }))
	{
		Error = TEXT("Invalid service result: ") + Method->Name;
		return false;
	}
	Reply.Output = MoveTemp(Result.Output);
	return true;
}

bool FServiceDirectory::Complete(const FModCallFrame& Frame, const Env::FCall& Call, FString& Error)
{
	const auto& Message = *Call.Service;
	auto* Request = Pending.Find(Message.Ticket);
	const bool bCancel = Message.Operation == EServiceOperation::Cancel;
	if (!Request || Request->bFinished ||
	    (Request->WorldId && (!Frame.State || Request->WorldId != Frame.State->WorldId)) ||
	    (bCancel ? Request->Caller : Request->Provider).Instance != Frame.Receiver.Info.InstanceId)
	{
		return false;
	}
	return Finish(Message.Ticket, Message.Operation != EServiceOperation::Complete, Call.Input, Error);
}

bool FServiceDirectory::Finish(uint64 Ticket, bool bFailed, TConstArrayView<uint8> Bytes, FString& Error)
{
	auto* Request = Pending.Find(Ticket);
	if (!Request || Request->bFinished || !Request->Provider.Owner.IsValid() ||
	    (Request->WorldId && (!Request->World.IsValid() || !IsCallable(*Request->World.Pin()))))
	{
		return false;
	}
	const auto& Contract = *Request->Provider.Interface;
	const auto* Method = Contract.FindMethod(Request->Method);
	if (!Method || (bFailed && !Bytes.IsEmpty()) || Bytes.Num() > MaxQueuedBytes - QueuedBytes)
	{
		return false;
	}
	TArray<uint8> Owned;
	Owned.Append(Bytes.GetData(), Bytes.Num());
	if (!bFailed &&
	    !Env::Contract::Project(Contract, *Method, true, Owned, [](const FString&, uint64&) { return false; }))
	{
		Error = TEXT("Invalid asynchronous service response.");
		return false;
	}
	QueuedBytes += Owned.Num();
	Request->Bytes = MoveTemp(Owned);
	Request->bFailed = bFailed;
	Request->bFinished = true;
	Completed.Add(Ticket);
	Error.Reset();
	return true;
}

void FServiceDirectory::Retire(uint64 WorldId, const FEndpoint* Provider)
{
	for (auto& Pair : Pending)
	{
		auto& Request = Pair.Value;
		if (Provider
		        ? (Provider->Instance != Request.Provider.Instance || Provider->Interface != Request.Provider.Interface)
		        : Request.WorldId != WorldId)
		{
			continue;
		}
		if (!Request.bFinished)
		{
			Completed.Add(Pair.Key);
		}
		QueuedBytes -= Request.Bytes.Num();
		Request.Bytes.Reset();
		Request.bFinished = Request.bFailed = true;
	}
}

void FServiceDirectory::Tick()
{
	const int32 Count = FMath::Min(128, Completed.Num());
	TArray<uint64> Batch;
	Batch.Append(Completed.GetData(), Count);
	Completed.RemoveAt(0, Count, EAllowShrinking::No);
	for (const uint64 Ticket : Batch)
	{
		FRequest Request;
		if (!Pending.RemoveAndCopyValue(Ticket, Request))
		{
			continue;
		}
		QueuedBytes -= Request.Bytes.Num();
		const auto State = Request.World.Pin();
		auto* World = State && IsCallable(*State) ? State.Get() : nullptr;
		if (!World && Request.WorldId)
		{
			Request.bFailed = true;
			Request.Bytes.Reset();
		}
		const auto Caller = Request.Caller.Program.Pin();
		const auto* Receiver = Resolve(Request.Caller, World);
		if (!Caller || !Receiver || !Request.Caller.Owner.IsValid())
		{
			continue;
		}
		if (World)
		{
			++World->DispatchDepth;
		}
		ON_SCOPE_EXIT
		{
			if (World)
			{
				World->FinishDispatch();
			}
		};
		// Consume the ticket before calling out. Nested calls cannot deliver the same result twice.
		const auto Op = Request.bFailed ? EServiceOperation::Failure : EServiceOperation::Result;
		const Env::FServiceMessage Message{Op, Request.Method, Ticket};
		const Env::FCall Response{
		    Request.Provider.Interface->Name, Request.Signature, TEXT("Service"), Request.Bytes, nullptr, &Message};
		FModCallFrame Frame{*Receiver, World, {}, Response, {}};
		Frame.bServiceDelivery = true;
		Env::FReply Reply;
		FString Error;
		if (!Caller->Dispatch(Frame, Reply, Error))
		{
			UE_LOG(LogModExtensionHost, Warning, TEXT("Service completion failed for %s: %s"), *Request.Caller.ModId,
			       *Error);
		}
	}
}
} // namespace Mod::Extension
