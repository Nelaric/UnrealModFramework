// Copyright (c) 2026 Nelaric Contributors
// Execute only SDK-approved overrides. All authority is borrowed from Dispatch.
#include "ModBPInternal.h"

#include "Containers/StringConv.h"
#include "Engine/LatentActionManager.h"
#include "Engine/World.h"
#include "Misc/Paths.h"
#include "ModBehavior.h"
#include "ModLoader.h"
#include "TimerManager.h"

#include <cstring>

namespace Mod::BP
{
namespace
{
/// Lives on the game-thread stack. Nested calls suspend the previous frame.
struct FBlueprintFrame
{
	UObject* Owner;
	Env::IModCallContext& Context;
	const Env::FCall& Incoming;
	FString NextError;
};

FBlueprintFrame* ActiveFrame = nullptr;

bool Request(const UObject* Owner, const Env::FCall& Call, TArray<uint8>& Output)
{
	Output.Reset();
	if (!IsCurrentOwner(Owner))
	{
		return false;
	}
	Env::FReply Result;
	FString Error;
	// Re-entry via another language must not borrow the suspended Blueprint.
	auto& Context = ActiveFrame->Context;
	const TGuardValue<FBlueprintFrame*> Suspend(ActiveFrame, nullptr);
	if (!Context.Invoke(Call, Result, Error))
	{
		return false;
	}
	Output = MoveTemp(Result.Output);
	return true;
}

FModLoadNotification DescribeLoad(const Loader::FMountedPackage& Package)
{
	FModLoadNotification Notice;
	Notice.ModId = Package.ModId;
	Notice.Version = Package.Version;
	// A pinned mounted package is a successful load. Only the loader knows
	// whether the package was already present during the startup scan.
	Notice.bSucceeded = true;
	const auto Results = Loader::IModLoaderModule::Get().GetStartupResults();
	if (const auto* Found = Results.FindByPredicate(
	        [&](const Loader::FLoadResult& Result)
	        {
		        return Result.IsSuccess() && Result.Package.ModId == Package.ModId &&
		               Result.Package.ArchiveSha256 == Package.ArchiveSha256;
	        }))
	{
		Notice.InputName = FPaths::GetCleanFilename(Found->Path);
		Notice.bAlreadyMounted = Found->bAlreadyMounted;
		Notice.bStartup = true;
	}
	return Notice;
}

/** @brief One concrete class per host-assigned scope.
 * @details The environment drains all dispatch frames before Close
 * releases the GC pin and callback references.
 */
class FBlueprintInstance final : public Env::IModInstance
{
public:
	FBlueprintInstance(UObject& Object, const FPreparedClass& Prepared, const Loader::FMountedPackage& Package)
	    : Receiver(&Object), Overrides(Prepared.Overrides)
	{
		if (Prepared.Description.Scope == Env::EScope::GameInstance)
		{
			Notification.ModId = Package.ModId;
			if (Overrides.ContainsByPredicate([](const FOverride& Entry)
			                                  { return Entry.Callback.OperationId == TEXT("OnModLoadCompleted"); }))
			{
				Notification = DescribeLoad(Package);
			}
			// The current ModLoader root always notifies on release. Delay
			// attaching a scripted unload handler until activation has committed.
			if (!Overrides.ContainsByPredicate([](const FOverride& Entry)
			                                   { return Entry.Callback.OperationId == TEXT("OnModBeforeUnload"); }))
			{
				CastChecked<UModInstance>(&Object)->SetExtensionGameInstance(Package.ModId);
				bAttached = true;
			}
		}
	}

	~FBlueprintInstance() override
	{
		Close();
	}

	bool Dispatch(const Env::FCall& Call, Env::IModCallContext& Context, Env::FReply& Reply, FString& OutError) override
	{
		Reply = {};
		OutError.Reset();
		if (!IsInGameThread() || !IsValid(Receiver.Get()) || bUnloaded)
		{
			OutError = TEXT("Blueprint dispatch requires a live game-thread receiver.");
			return false;
		}
		UObject* Owner = Receiver.Get();
		const FOverride* Binding = Overrides.FindByPredicate(
		    [&](const FOverride& Item)
		    { return Matches(Item.Callback, Call.OperationId, Call.SignatureId, Call.Stage); });
		UFunction* Function = Binding ? Binding->Function.Get() : nullptr;
		if (!Function || Function->GetOuter() != Owner->GetClass() ||
		    Owner->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists) ||
		    Owner->FindFunction(Function->GetFName()) != Function)
		{
			OutError = TEXT("Unbound or expired Blueprint override: ") + Call.OperationId;
			return false;
		}

		FBlueprintFrame Frame{Owner, Context, Call, {}};
		const TGuardValue Guard(ActiveFrame, &Frame);
		if (auto* Instance = Cast<UModInstance>(Owner))
		{
			if (!Call.Input.IsEmpty() || Call.Stage != TEXT("Lifecycle"))
			{
				OutError = TEXT("Invalid Blueprint lifecycle payload.");
				return false;
			}
			if (!bAttached)
			{
				// An activation rollback must not produce a guest unload call.
				Instance->SetExtensionGameInstance(Notification.ModId);
				bAttached = true;
			}
			if (Call.OperationId == TEXT("OnModLoadCompleted"))
			{
				const FScopedModWorld WorldScope(Instance, nullptr);
				Instance->ExecuteOnModLoadCompleted(Notification);
			}
			else if (Call.OperationId == TEXT("OnModBeforeUnload"))
			{
				// The root sends the reflected notification itself, before
				// revoking its identity. Never send a second ProcessEvent.
				bUnloaded = true;
				bAttached = false;
				Instance->ReleaseExtensionGameInstance();
			}
			else
			{
				Instance->ProcessEvent(Function, nullptr);
			}
		}
		else
		{
			UWorld* World = Owner->GetWorld();
			if (!IsValid(World) || World->bIsTearingDown || World != Owner->GetOuter())
			{
				OutError = TEXT("Blueprint receiver has no live World.");
				return false;
			}
			// ExecuteX events have no payload pins. The host retains the
			// projected value, current source and downstream result for Next.
			Owner->ProcessEvent(Function, nullptr);
		}
		OutError = MoveTemp(Frame.NextError);
		return OutError.IsEmpty();
	}

	bool DispatchSubscription(const Env::FCall& Call, Env::IModCallContext& Context,
	                          const Env::FEventSubscription& Subscription, Env::FReply& Reply,
	                          FString& OutError) override
	{
		Reply = {};
		UObject* Owner = Receiver.Get();
		if (bUnloaded || !IsValid(Owner) || Owner->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			OutError = TEXT("Expired Blueprint subscription receiver.");
			return false;
		}
		return Mod::BP::DispatchSubscription(*Owner, Call, Context, Subscription.Deliver, OutError);
	}

	void Close() override
	{
		check(IsInGameThread());
		if (!Receiver.Get())
		{
			return;
		}
		bUnloaded = true;
		Overrides.Reset();
		// Teardown of one environment must not inherit an outer receiver's
		// authority if it runs reentrantly during a different Mod's callback.
		const TGuardValue<FBlueprintFrame*> Suspend(ActiveFrame, nullptr);
		if (auto* Instance = Cast<UModInstance>(Receiver.Get()))
		{
			if (bAttached)
			{
				bAttached = false;
				Instance->ReleaseExtensionGameInstance();
			}
		}
		else if (UWorld* World = Receiver->GetWorld(); IsValid(World))
		{
			// A partially activated World may never reach the game's normal
			// ReleaseBehavior path. Do not leave latent work on a dead receiver.
			World->GetLatentActionManager().RemoveActionsForObject(Receiver.Get());
			World->GetTimerManager().ClearAllTimersForObject(Receiver.Get());
		}
		Receiver.Reset();
	}

private:
	TStrongObjectPtr<UObject> Receiver;
	TArray<FOverride> Overrides;
	FModLoadNotification Notification;
	bool bAttached = false;
	bool bUnloaded = false;
};
} // namespace

TUniquePtr<Env::IModInstance> MakeInstance(UObject& Object, const FPreparedClass& Prepared,
                                           const Loader::FMountedPackage& Package)
{
	return MakeUnique<FBlueprintInstance>(Object, Prepared, Package);
}

bool IsCurrentOwner(const UObject* Owner)
{
	return IsInGameThread() && ActiveFrame && Owner == ActiveFrame->Owner && IsValid(Owner);
}

TConstArrayView<uint8> EventInput(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId)
{
	if (!IsCurrentOwner(Owner) || !OperationId || !SignatureId)
	{
		return {};
	}
	const auto& Call = ActiveFrame->Incoming;
	if (!Call.Stage.Equals(TEXT("Event"), ESearchCase::CaseSensitive) ||
	    !Call.OperationId.Equals(OperationId, ESearchCase::CaseSensitive) ||
	    !Call.SignatureId.Equals(SignatureId, ESearchCase::CaseSensitive))
	{
		return {};
	}
	return Call.Input;
}

bool DispatchSubscription(UObject& Owner, const Env::FCall& Call, Env::IModCallContext& Context,
                          TFunctionRef<bool()> Deliver, FString& OutError)
{
	OutError.Reset();
	if (!IsInGameThread() || !IsValid(&Owner) || !IsValid(Owner.GetWorld()) || Owner.GetWorld()->bIsTearingDown ||
	    (!Owner.IsA<UModInstance>() && !Owner.IsA<UModBehavior>()) || Call.OperationId.IsEmpty() ||
	    Call.SignatureId.IsEmpty() || !Call.Stage.Equals(TEXT("Event"), ESearchCase::CaseSensitive))
	{
		OutError = TEXT("Invalid Blueprint subscription receiver or event.");
		return false;
	}
	FBlueprintFrame Frame{&Owner, Context, Call, {}};
	const TGuardValue Guard(ActiveFrame, &Frame);
	if (!Deliver())
	{
		OutError = TEXT("The Blueprint subscription expired before delivery.");
		return false;
	}
	return true;
}

bool Invoke(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId, TConstArrayView<uint8> Input,
            TArray<uint8>& Output)
{
	Output.Reset();
	if (!OperationId || !*OperationId || !SignatureId || !*SignatureId)
	{
		return false;
	}
	return Request(Owner, {OperationId, SignatureId, TEXT("API"), Input}, Output);
}

bool Next(UObject& Owner, FString& OutError)
{
	OutError.Reset();
	if (!IsCurrentOwner(&Owner) || ActiveFrame->Incoming.Stage != TEXT("On"))
	{
		OutError = TEXT("Next requires the active Blueprint On receiver.");
		return false;
	}
	auto& Frame = *ActiveFrame;
	Env::FReply Result;
	// The host retains the original projected input. An empty Blueprint
	// continuation selects it without serializing an arbitrary UE value.
	const auto& Incoming = Frame.Incoming;
	const Env::FCall Call{Incoming.OperationId, Incoming.SignatureId, Incoming.Stage, {}};
	const TGuardValue<FBlueprintFrame*> Suspend(ActiveFrame, nullptr);
	if (!Frame.Context.Next(Call, Result, OutError))
	{
		Frame.NextError = OutError;
		return false;
	}
	return true;
}

FArguments::FArguments(uint64 Target)
{
	Add(Target);
}

bool FArguments::ReserveField(int32 Size)
{
	constexpr int32 MaxRequestBytes = 1024 * 1024;
	bValid = bValid && Size >= 0 && Size <= MaxRequestBytes - Bytes.Num();
	return bValid;
}

void FArguments::AddText(const FString& Text)
{
	constexpr int32 MaxTextBytes = 4096;
	if (!bValid || Text.Len() > MaxTextBytes)
	{
		bValid = false;
		return;
	}
	const FTCHARToUTF8 UTF8(*Text, Text.Len());
	if (UTF8.Length() > MaxTextBytes || (UTF8.Length() && std::memchr(UTF8.Get(), 0, UTF8.Length())))
	{
		bValid = false;
		return;
	}
	Add(static_cast<uint32>(UTF8.Length()));
	if (ReserveField(UTF8.Length()) && UTF8.Length())
	{
		Bytes.Append(reinterpret_cast<const uint8*>(UTF8.Get()), UTF8.Length());
	}
}

void FArguments::AddAlias(const UObject* Owner, const FString& Alias, const TCHAR* Type)
{
	if (!bValid || Alias.IsEmpty() || !Type || !*Type)
	{
		bValid = false;
		return;
	}
	FArguments Lookup;
	Lookup.AddText(Alias);
	Lookup.AddText(Type);
	TArray<uint8> Output;
	uint64 Token = 0;
	if (!Lookup.bValid ||
	    !Request(Owner, {TEXT("FindObject"), TEXT("umf.sdk.v1"), TEXT("SDK"), Lookup.Bytes}, Output) ||
	    !Read(Output, Token) || !Token)
	{
		bValid = false;
		return;
	}
	Add(Token);
}

bool FArguments::Call(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId,
                      TArray<uint8>& Output) const
{
	Output.Reset();
	return bValid && Mod::BP::Invoke(Owner, OperationId, SignatureId, Bytes, Output);
}
} // namespace Mod::BP
