// Copyright (c) 2026 Nelaric Contributors
#include "ModSave.h"

#include "ConvenienceWorld.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "ModConvenienceSave.h"
#include "ModExtensionSave.h"
#include "ModExtensionSession.h"
#include "ModExtensionSubsystem.h"
#include "ModLoader.h"

namespace Mod::Convenience
{
namespace
{
struct FFieldBinding
{
	TWeakObjectPtr<UObject> Owner;
	TWeakObjectPtr<UWorld> World;
	const void* Address = nullptr;
	FString Type;
	TArray<uint8> Initial;
	FWriteField Write;
	FReadField Read;
};

struct FSaveSession
{
	FString Slot = TEXT("UMF_Variables");
	int32 User = 0;
	bool bBusy = false;
	TStrongObjectPtr<UModConvenienceSave> Current;
	TMap<FString, FFieldBinding> Bindings;
};

TMap<TWeakObjectPtr<UGameInstance>, TSharedPtr<FSaveSession>> Sessions;

TSharedPtr<FSaveSession> FindSession(const UObject* Context)
{
	if (!IsInGameThread() || !IsValid(Context) || Context->IsTemplate())
	{
		return {};
	}
	UWorld* World = Context->GetWorld();
	auto* Game = World ? World->GetGameInstance() : Cast<UGameInstance>(const_cast<UObject*>(Context));
	if (!IsValid(Game))
	{
		return {};
	}
	auto& Entry = Sessions.FindOrAdd(Game);
	if (!Entry)
	{
		Entry = MakeShared<FSaveSession>();
	}
	return Entry->bBusy ? nullptr : Entry;
}

FString ScopedKey(const UObject* Context, FName Key)
{
	const FString Scope = SaveNamespace(Context);
	return Scope.IsEmpty() || Key.IsNone() ? FString() : Scope + TEXT("/") + Key.ToString();
}

bool OpenDefault(FSaveSession& Session)
{
	if (Session.Current.IsValid())
	{
		return true;
	}
	if (UGameplayStatics::DoesSaveGameExist(Session.Slot, Session.User))
	{
		auto* Existing = Cast<UModConvenienceSave>(UGameplayStatics::LoadGameFromSlot(Session.Slot, Session.User));
		if (!Existing || Existing->Format != 1 || !Existing->Payload.IsEmpty())
		{
			return false;
		}
		Session.Current.Reset(Existing);
	}
	else
	{
		Session.Current.Reset(::NewObject<UModConvenienceSave>());
	}
	return true;
}

bool CaptureIdentity(UWorld& World, UModConvenienceSave& Save)
{
	auto* Extensions = World.GetSubsystem<UModExtensionSubsystem>();
	Loader::FGameplayRelease Release;
	if (!Extensions || !Extensions->IsReady() || !Loader::IModLoaderModule::ReadGameplayRelease(Release))
	{
		return false;
	}
	Extension::FModSavePolicy Policy;
	Policy.BaseRelease = Release.ReleaseId;
	Policy.ExportContract = Extension::FModNetworkHandshake::GetContractDigest();
	Extension::FModSaveSnapshot Snapshot;
	FString Error;
	if (!Extension::FModExtensionSave::Capture(*Extensions, Policy, Snapshot, Error))
	{
		return false;
	}
	Save.Release = Policy.BaseRelease;
	Save.Contract = Policy.ExportContract;
	Save.RequiredMods.Reset();
	for (const auto& Record : Snapshot.Mods)
	{
		if (Record.bRequired)
		{
			Save.RequiredMods.Add(Record.ModId);
		}
	}
	return true;
}

bool Compatible(UWorld& World, const UModConvenienceSave& Save)
{
	auto* Extensions = World.GetSubsystem<UModExtensionSubsystem>();
	Loader::FGameplayRelease Release;
	if (Save.Format != 1 || !Extensions || !Extensions->IsReady() ||
	    !Loader::IModLoaderModule::ReadGameplayRelease(Release) || Release.ReleaseId != Save.Release ||
	    Save.Contract != Extension::FModNetworkHandshake::GetContractDigest())
	{
		return false;
	}
	const auto Active = Extensions->GetPackageRevisions();
	for (const auto& Required : Save.RequiredMods)
	{
		if (!Active.Contains(Required))
		{
			return false;
		}
	}
	return true;
}

bool Stage(const FFieldBinding& Binding, const FModConvenienceValue* Value, FMemberAction& Apply)
{
	if (Value && Value->Type != Binding.Type)
	{
		return false;
	}
	Apply = Binding.Read(Value ? Value->Bytes : Binding.Initial);
	return !!Apply;
}
} // namespace

void RemoveSaveBindings(UWorld* World)
{
	for (auto It = Sessions.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
			continue;
		}
		if (!It.Value()->bBusy)
		{
			for (auto Field = It.Value()->Bindings.CreateIterator(); Field; ++Field)
			{
				if (!Field.Value().Owner.IsValid() || Field.Value().World.Get() == World)
				{
					Field.RemoveCurrent();
				}
			}
		}
	}
}

void StopSaving()
{
	Sessions.Reset();
}

bool ReadField(const UObject* Context, FName Key, const FString& Type, TArray<uint8>& Bytes)
{
	const auto Session = FindSession(Context);
	if (!Session)
	{
		return false;
	}
	TGuardValue<bool> Guard(Session->bBusy, true);
	if (OpenDefault(*Session))
	{
		const auto* Value = Session->Current->Fields.Find(ScopedKey(Context, Key));
		if (Value && Value->Type == Type)
		{
			Bytes = Value->Bytes;
			return true;
		}
	}
	return false;
}

bool WriteField(const UObject* Context, FName Key, const FString& Type, TArray<uint8> Bytes)
{
	const auto Session = FindSession(Context);
	if (!Session)
	{
		return false;
	}
	TGuardValue<bool> Guard(Session->bBusy, true);
	const FString Id = ScopedKey(Context, Key);
	if (Id.IsEmpty() || !OpenDefault(*Session))
	{
		return false;
	}
	auto* Binding = Session->Bindings.Find(Id);
	FMemberAction Apply;
	FModConvenienceValue Next;
	Next.Type = Type;
	Next.Bytes = MoveTemp(Bytes);
	if (Binding && Binding->Owner.IsValid() && !Stage(*Binding, &Next, Apply))
	{
		return false;
	}
	auto& Fields = Session->Current->Fields;
	FModConvenienceValue Old;
	const bool bHadPrevious = Fields.RemoveAndCopyValue(Id, Old);
	Fields.Add(Id, MoveTemp(Next));
	if (!UGameplayStatics::SaveGameToSlot(Session->Current.Get(), Session->Slot, Session->User))
	{
		Fields.Remove(Id);
		if (bHadPrevious)
		{
			Fields.Add(Id, MoveTemp(Old));
		}
		return false;
	}
	if (Apply && Binding->Owner.IsValid())
	{
		Apply(*Binding->Owner.Get());
	}
	return true;
}

bool BindField(UObject* Context, FName Key, const FString& Type, const void* Address, FWriteField Write,
               FReadField Read)
{
	const auto Session = FindSession(Context);
	if (!Session)
	{
		return false;
	}
	TGuardValue<bool> Guard(Session->bBusy, true);
	const FString Id = ScopedKey(Context, Key);
	if (Id.IsEmpty() || !OpenDefault(*Session))
	{
		return false;
	}
	if (const auto* Prior = Session->Bindings.Find(Id); Prior && Prior->Owner.IsValid())
	{
		return Prior->Owner.Get() == Context && Prior->Address == Address && Prior->Type == Type;
	}
	FFieldBinding Binding;
	Binding.Owner = Context;
	Binding.World = Context->GetWorld();
	Binding.Address = Address;
	Binding.Type = Type;
	Binding.Write = MoveTemp(Write);
	Binding.Read = MoveTemp(Read);
	if (!Binding.Write(*Context, Binding.Initial))
	{
		return false;
	}
	if (const auto* Value = Session->Current->Fields.Find(Id))
	{
		FMemberAction Apply;
		if (!Stage(Binding, Value, Apply))
		{
			return false;
		}
		Apply(*Context);
	}
	Session->Bindings.Add(Id, MoveTemp(Binding));
	return true;
}
} // namespace Mod::Convenience

namespace Mod
{
bool SaveGameToSlot(const UObject* Context, USaveGame* SaveGame, const FString& SlotName, int32 UserIndex)
{
	const auto Session = Convenience::FindSession(Context);
	if (!Session || !IsValid(SaveGame) || !Context->GetWorld() || SlotName.IsEmpty() || !Convenience::IsHost(Context))
	{
		return false;
	}
	TGuardValue<bool> Guard(Session->bBusy, true);
	TStrongObjectPtr<UModConvenienceSave> Next(::NewObject<UModConvenienceSave>());
	if (!Convenience::CaptureIdentity(*Context->GetWorld(), *Next.Get()) ||
	    !UGameplayStatics::SaveGameToMemory(SaveGame, Next->Payload))
	{
		return false;
	}
	if (Session->Current.IsValid() && Session->User == UserIndex)
	{
		// Carry optional Mod records even when the current World has no owner for them.
		Next->Fields = Session->Current->Fields;
	}
	for (const auto& Pair : Session->Bindings)
	{
		const auto& Binding = Pair.Value;
		if (Binding.Owner.IsValid() && Binding.World.Get() == Context->GetWorld())
		{
			FModConvenienceValue Value;
			Value.Type = Binding.Type;
			if (!Binding.Write(*Binding.Owner.Get(), Value.Bytes))
			{
				return false;
			}
			Next->Fields.Add(Pair.Key, MoveTemp(Value));
		}
	}
	if (!UGameplayStatics::SaveGameToSlot(Next.Get(), SlotName, UserIndex))
	{
		return false;
	}
	Session->Current = MoveTemp(Next);
	Session->Slot = SlotName;
	Session->User = UserIndex;
	return true;
}

USaveGame* LoadGameFromSlot(const UObject* Context, const FString& SlotName, int32 UserIndex)
{
	const auto Session = Convenience::FindSession(Context);
	if (!Session || !Context->GetWorld() || SlotName.IsEmpty() || !Convenience::IsHost(Context))
	{
		return nullptr;
	}
	TGuardValue<bool> Guard(Session->bBusy, true);
	TStrongObjectPtr<USaveGame> Stored(UGameplayStatics::LoadGameFromSlot(SlotName, UserIndex));
	if (!Stored.IsValid())
	{
		return nullptr;
	}
	auto* Envelope = Cast<UModConvenienceSave>(Stored.Get());
	TStrongObjectPtr<UModConvenienceSave> Next(Envelope ? Envelope : ::NewObject<UModConvenienceSave>());
	if (Envelope ? !Convenience::Compatible(*Context->GetWorld(), *Envelope)
	             : !Convenience::CaptureIdentity(*Context->GetWorld(), *Next.Get()) ||
	                   !UGameplayStatics::SaveGameToMemory(Stored.Get(), Next->Payload))
	{
		return nullptr;
	}

	TArray<TPair<TWeakObjectPtr<UObject>, Convenience::FMemberAction>> Changes;
	for (const auto& Pair : Session->Bindings)
	{
		const auto& Binding = Pair.Value;
		if (Binding.Owner.IsValid() && Binding.World.Get() == Context->GetWorld())
		{
			Convenience::FMemberAction Apply;
			if (!Convenience::Stage(Binding, Next->Fields.Find(Pair.Key), Apply))
			{
				return nullptr;
			}
			Changes.Emplace(Binding.Owner, MoveTemp(Apply));
		}
	}
	TStrongObjectPtr<USaveGame> Result(Envelope ? UGameplayStatics::LoadGameFromMemory(Next->Payload) : Stored.Get());
	if (!Result.IsValid())
	{
		return nullptr;
	}
	Session->Current = MoveTemp(Next);
	Session->Slot = SlotName;
	Session->User = UserIndex;
	for (auto& Change : Changes)
	{
		if (UObject* Owner = Change.Key.Get())
		{
			Change.Value(*Owner);
		}
	}
	return Result.Get();
}
} // namespace Mod
