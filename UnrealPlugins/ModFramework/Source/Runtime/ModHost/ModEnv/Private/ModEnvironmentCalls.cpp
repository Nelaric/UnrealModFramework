// Copyright (c) 2026 Nelaric Contributors
// Forward synchronous calls only within the active, game-owned receiver frame.
#include "ModEnvironmentObjects.h"
#include "ModAPINative.h"
#include "ModServiceDirectory.h"

#include "Containers/StringConv.h"
#include "ModExtensionWorld.h"

namespace Mod::Extension
{
FModCallFrame::~FModCallFrame()
{
	if (Context)
	{
		API::FNativeAccess::Close(Context);
	}
}

bool FModProgram::Invoke(uint64 InstanceId, const Env::FCall& Call, Env::FReply& Reply, FString& Error)
{
	Reply = {};
	Error.Reset();
	if (!IsInGameThread() || !Active || !Package || Active->Receiver.Info.InstanceId != InstanceId)
	{
		Error = TEXT("No matching Mod invocation.");
		return false;
	}
	if (Call.Service)
	{
		auto Services = Directory.Pin();
		if (!Services || Call.Event || !Call.Stage.Equals(TEXT("Service"), ESearchCase::CaseSensitive))
		{
			Error = TEXT("Service session is unavailable.");
			return false;
		}
		return Services->Invoke(*Package, *Active, Call, Reply, Error);
	}
	if (Call.Stage == TEXT("SDK") && Call.OperationId == TEXT("Log") && Call.SignatureId == TEXT("umf.sdk.v1"))
	{
		if (Call.Input.Num() > 4096 || Call.Input.Contains(0))
		{
			Error = TEXT("Invalid SDK log payload.");
			return false;
		}
		if (!Call.Input.IsEmpty())
		{
			const FUTF8ToTCHAR Message(reinterpret_cast<const ANSICHAR*>(Call.Input.GetData()), Call.Input.Num());
			UE_LOG(LogModExtensionHost, Log, TEXT("[%s] %.*s"), *Package->ModId, Message.Length(), Message.Get());
		}
		return true;
	}
	auto* State = Active->State;
	auto* Owner = Active->Receiver.Owner.Get();
	if (!State || State->EnvironmentFrame != Active || !IsValid(Owner) || !State->Owns(*Owner) ||
	    !State->HasCurrentAPIRegistry() || !State->APIRegistry || !Active->Receiver.Access ||
	    (Active->Source.IsStale() || (Active->Source.IsValid() && Active->Source->GetWorld() != State->World.Get())))
	{
		Error = TEXT("Game access requires a live World receiver and source.");
		return false;
	}
	Env::FReply Result;
	if (!Active->Receiver.Access->Invoke(*Active, Call, Result, Error))
	{
		return false;
	}
	Reply = MoveTemp(Result);
	return true;
}

bool FModProgram::Next(uint64 InstanceId, const Env::FCall& Call, Env::FReply& Reply, FString& Error)
{
	Reply = {};
	Error.Reset();
	if (!IsInGameThread() || !Active || !Active->Continue || Active->Receiver.Info.InstanceId != InstanceId ||
	    !Active->State || Active->State->EnvironmentFrame != Active ||
	    Active->State->Phase != FModExtensionWorld::EPhase::Ready || !Active->Source.IsValid() ||
	    Active->Source->GetWorld() != Active->State->World.Get() || Call.Stage != TEXT("On") ||
	    Active->Call.Stage != Call.Stage || Active->Call.OperationId != Call.OperationId ||
	    Active->Call.SignatureId != Call.SignatureId)
	{
		Error = TEXT("Missing or expired On continuation.");
		return false;
	}
	// Consume before reentry. The channel's own frame retains any committed result.
	auto Continue = MoveTemp(Active->Continue);
	Active->Continue = {};
	TArray<uint8> Result;
	if (!Continue(Call.Input, Result, Error))
	{
		return false;
	}
	Reply.Output = MoveTemp(Result);
	return true;
}
} // namespace Mod::Extension
