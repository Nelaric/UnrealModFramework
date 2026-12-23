// Copyright (c) 2026 Nelaric Contributors
/** @file ModEnvironmentAssets.cpp
 * @brief Resolve script asset declarations in the requesting Mod.
 */
#include "ModEnvironmentAssets.h"

#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Misc/ScopeExit.h"
#include "ModAPINative.h"
#include "ModEnvironmentHost.h"
#include "ModExtensionWorld.h"
#include "UObject/SoftObjectPath.h"

namespace Mod::Extension
{
namespace
{
// Walk reflected parents so optional plugins and SDK types need no link-time dependency.
bool MatchesAssetType(const UClass* Class, const FString& Type)
{
	for (; Class; Class = Class->GetSuperClass())
	{
		if (Class->GetName().Equals(Type, ESearchCase::CaseSensitive) ||
		    Class->GetPathName().Equals(Type, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}
} // namespace

FModAssetAccess::~FModAssetAccess()
{
	for (const auto& Pair : Pending)
	{
		Pair.Value.Handle->CancelHandle();
	}
}

TArray<uint64> FModAssetAccess::CancelWorld(uint64 WorldId)
{
	TArray<uint64> Cancelled;
	for (auto It = Pending.CreateIterator(); It; ++It)
	{
		if (It.Value().WorldId == WorldId)
		{
			It.Value().Handle->CancelHandle();
			Cancelled.Add(It.Key());
			It.RemoveCurrent();
		}
	}
	return Cancelled;
}

bool FModAssetAccess::Activate(const FAssetReferences& Table, const FString& Owner, FString& Error)
{
	return Table.LoadHard(Owner,
	                      [&](const FAssetReference& Ref)
	                      {
		                      if (!Publish(Ref, FSoftObjectPath(Ref.Path).TryLoad(), true))
		                      {
			                      Error =
			                          TEXT("Cannot load hard asset reference ") + Ref.Source + TEXT(" as ") + Ref.Type;
			                      return false;
		                      }
		                      return true;
	                      });
}

UObject* FModAssetAccess::Find(uint64 Token) const
{
	const auto* View = Views.Find(Token);
	return View ? View->Object.Get() : nullptr;
}

uint64 FModAssetAccess::Publish(const FAssetReference& Ref, UObject* Object, bool bRetain)
{
	if (!IsValid(Object) || !Object->GetPathName().Equals(Ref.Path, ESearchCase::IgnoreCase) ||
	    !MatchesAssetType(Ref.bClass ? Cast<UClass>(Object) : Object->GetClass(), Ref.Type))
	{
		return 0;
	}
	const FObjectKey Key(Object);
	uint64 Token = Tokens.FindRef(Key);
	if (!Token)
	{
		if (Views.Num() >= 4096)
		{
			for (auto It = Tokens.CreateIterator(); It; ++It)
			{
				if (!Find(It.Value()))
				{
					Views.Remove(It.Value());
					It.RemoveCurrent();
				}
			}
			if (Views.Num() >= 4096)
			{
				return 0;
			}
		}
		Token = API::FNativeAccess::AllocateAssetToken();
		if (!Token)
		{
			return 0;
		}
		Tokens.Add(Key, Token);
		Views.Add(Token).Object = Object;
	}
	if (bRetain)
	{
		auto& View = Views.FindChecked(Token);
		if (Ref.bSoft)
		{
			if (View.Leases == MAX_uint32)
			{
				return 0;
			}
			++View.Leases;
		}
		else
		{
			View.bHard = true;
		}
		View.Pin.Reset(Object);
	}
	return Token;
}

bool FModAssetAccess::Invoke(FModProgram& Program, FModCallFrame& Frame, const FAssetReferences& Table,
                             TConstArrayView<uint8> Bytes, Env::FReply& Reply, FString& Error)
{
	using API::FProjectedCall;
	auto Return = [&](uint64 Result)
	{
		Reply.Output.Append(reinterpret_cast<const uint8*>(&Result), sizeof(Result));
		Error.Reset();
		return true;
	};
	Error = TEXT("Invalid script asset request.");
	FString Operation;
	if (!FProjectedCall::ReadText(Bytes, Operation))
	{
		return false;
	}
	if (Operation == TEXT("Cancel") || Operation == TEXT("Release") || Operation == TEXT("Valid"))
	{
		uint64 Id = 0;
		if (!FProjectedCall::ReadNumber(Bytes, Id) || !Bytes.IsEmpty())
		{
			return false;
		}
		if (Operation == TEXT("Valid"))
		{
			return Return(Find(Id) != nullptr);
		}
		if (Operation == TEXT("Cancel"))
		{
			FPending Request{};
			if (!Pending.RemoveAndCopyValue(Id, Request))
			{
				return Return(0);
			}
			Request.Handle->CancelHandle();
			return Return(1);
		}
		auto* View = Views.Find(Id);
		if (!View || !View->Leases)
		{
			return Return(0);
		}
		if (!--View->Leases && !View->bHard)
		{
			View->Pin.Reset();
		}
		return Return(1);
	}

	FString Source, Type, Base;
	uint8 Flags = 0;
	if (!FProjectedCall::ReadNumber(Bytes, Flags) || Flags > 3 || !FProjectedCall::ReadText(Bytes, Type) ||
	    !FProjectedCall::ReadText(Bytes, Source) ||
	    (Operation == TEXT("IsChildOf") && !FProjectedCall::ReadText(Bytes, Base)) || !Bytes.IsEmpty())
	{
		return false;
	}
	const bool bClass = (Flags & 1) != 0;
	const bool bSoft = (Flags & 2) != 0;
	Source = FAssetReference::SourcePath(Source, bClass);
	const auto* Match = Table.Entries.FindByPredicate(
	    [&](const FAssetReference& Entry)
	    {
		    return Entry.bClass == bClass && Entry.bSoft == bSoft && Entry.Source == Source && Entry.Type == Type &&
		           (Entry.Owner.IsEmpty() || Entry.Owner == Frame.Receiver.Info.Class.ClassId);
	    });
	if (!Match)
	{
		return Return(0);
	}
	const FAssetReference Ref = *Match;
	const FSoftObjectPath Path(Ref.Path);
	if (Operation == TEXT("Get"))
	{
		return Return(Publish(Ref, Path.ResolveObject(), false));
	}
	if (bClass && Operation == TEXT("IsChildOf"))
	{
		auto* Class = Cast<UClass>(Path.ResolveObject());
		return Return(Publish(Ref, Class, false) && MatchesAssetType(Class, Base));
	}
	if (bSoft && Operation == TEXT("LoadSynchronous"))
	{
		return Return(Publish(Ref, Path.TryLoad(), true));
	}
	if (bSoft && Operation == TEXT("LoadAsync"))
	{
		return Return(LoadAsync(Program, Frame, Ref));
	}
	return false;
}

uint64 FModAssetAccess::LoadAsync(FModProgram& Program, FModCallFrame& Frame, const FAssetReference& Ref)
{
	if (Pending.Num() >= 256 || !UAssetManager::IsInitialized())
	{
		return 0;
	}
	const uint64 Ticket = API::FNativeAccess::AllocateAssetToken();
	if (!Ticket)
	{
		return 0;
	}
	const TWeakPtr<FModProgram> WeakProgram = Program.AsShared();
	const TWeakPtr<FModAssetAccess> WeakAccess = AsShared();
	const TWeakObjectPtr<UObject> Owner(Frame.Receiver.Owner.Get());
	const uint64 WorldId = Frame.State ? Frame.State->WorldId : 0;
	TWeakPtr<FModExtensionWorld> WeakWorld;
	if (Frame.State)
	{
		WeakWorld = Frame.State->AsShared();
	}
	// Never keep a call frame, receiver array pointer or VM address across asynchronous work.
	auto Complete = [WeakProgram, WeakAccess, Owner, WorldId, WeakWorld, Ref, Ticket]()
	{
		const auto Access = WeakAccess.Pin();
		const auto Caller = WeakProgram.Pin();
		if (!Access || !Caller || !Owner.IsValid())
		{
			return;
		}
		const auto World = WeakWorld.Pin();
		if (WorldId && (!World || World->WorldId != WorldId || !World->World.IsValid() ||
		                World->Phase != FModExtensionWorld::EPhase::Ready))
		{
			return;
		}
		const auto* Receiver = World ? World->FindReceiver(*Owner.Get())
		                             : Caller->Persistent.FindByPredicate([&](const FModReceiver& Item)
		                                                                  { return Item.Owner.Get() == Owner.Get(); });
		FPending Request{};
		if (!Receiver || Receiver->Assets != Access || !Access->Pending.RemoveAndCopyValue(Ticket, Request))
		{
			return;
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
		const uint64 Result[] = {Ticket, Access->Publish(Ref, Request.Handle->GetLoadedAsset(), true)};
		const Env::FCall Call{TEXT("AssetLoaded"),
		                      TEXT("umf.asset.v1"),
		                      TEXT("Asset"),
		                      {reinterpret_cast<const uint8*>(Result), sizeof(Result)}};
		FModCallFrame Delivery{*Receiver, World.Get(), {}, Call, {}};
		Delivery.bAssetDelivery = true;
		Env::FReply Reply;
		FString Error;
		if (!Caller->Dispatch(Delivery, Reply, Error))
		{
			UE_LOG(LogModExtensionHost, Warning, TEXT("Asset callback for %s failed: %s"), *Ref.Source, *Error);
		}
	};
	auto Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
	    FSoftObjectPath(Ref.Path), FStreamableDelegate::CreateLambda(MoveTemp(Complete)));
	if (!Handle)
	{
		return 0;
	}
	Pending.Add(Ticket, FPending{WorldId, MoveTemp(Handle)});
	return Ticket;
}
} // namespace Mod::Extension
