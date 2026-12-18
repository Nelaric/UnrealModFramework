// Copyright (c) 2026 Nelaric Contributors
// Per-environment Blueprint preparation and per-scope receiver construction.
#include "ModBPInternal.h"
#include "ModBehavior.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Modules/ModuleManager.h"

namespace Mod::BP
{
bool ValidateProgram(const Env::FProgramView& Program, FString& Error)
{
	if (!Program.Files.IsEmpty() || Program.Assets.PackageRoot.IsEmpty() || Program.Classes.IsEmpty())
	{
		Error = TEXT("Blueprint requires cooked classes and no standalone program files.");
		return false;
	}
	for (const auto& Class : Program.Classes)
	{
		if (!Class.Entry.StartsWith(Program.Assets.PackageRoot, ESearchCase::CaseSensitive) ||
		    !Env::FindParent(Class.ParentTypeId, Class.Scope))
		{
			Error = Class.ClassId + TEXT(": unrecognized Blueprint entry or SDK parent.");
			return false;
		}
	}
	return true;
}

/// Own verified classes. ModEnv keeps the package pinned until after Close.
class FBlueprintExecutor final : public Env::IModExecutor
{
public:
	Env::FExecutorId GetId() const override
	{
		return ExecutorId;
	}

	bool Prepare(const Env::FProgramView& Program, FString& OutError) override
	{
		if (!IsInGameThread() || bClosed || !Classes.IsEmpty() || !Program.Notification ||
		    !Program.Notification->ModId.Equals(Program.ModId, ESearchCase::CaseSensitive))
		{
			OutError = TEXT("Missing or invalid mounted package context during Blueprint preparation.");
			return false;
		}
		// Reject the entire set against the mounted registry before loading any generated class.
		for (const auto& Description : Program.Classes)
		{
			if (!AdmitEntry(Program.Assets, Description, OutError))
			{
				return false;
			}
		}
		TMap<FString, FPreparedClass> Prepared;
		for (const auto& Description : Program.Classes)
		{
			if (!PrepareClass(Description, Prepared.Add(Description.ClassId), OutError))
			{
				return false;
			}
		}
		Notification = *Program.Notification;
		Classes = MoveTemp(Prepared);
		return true;
	}

	bool GetCallbackOrder(const FString& ClassId, const Env::FCallbackDesc& Callback,
	                      Env::FCallbackOrder& Out) const override
	{
		Out = {};
		const auto* Prepared = Classes.Find(ClassId);
		if (!Prepared || !Prepared->Class.IsValid())
		{
			return false;
		}
		if (Prepared->Description.Scope == Env::EScope::GameInstance)
		{
			return true;
		}
		const auto* Override = Prepared->Overrides.FindByPredicate([&](const FOverride& Item)
		{
			return Matches(Item.Callback, Callback.OperationId, Callback.SignatureId, Callback.Stage);
		});
		const auto* Defaults = Prepared->Class->GetDefaultObject<UModBehavior>();
		if (!Defaults || !Override || !Override->Function.IsValid())
		{
			return false;
		}
		FString Entry = Override->Function->GetName();
		Entry.RemoveFromStart(TEXT("Execute"), ESearchCase::CaseSensitive);
		if (const auto* Order = Defaults->CallbackOrder.Find(FName(*Entry)))
		{
			Out.Priority = Order->Priority;
			for (const FGuid& Id : Order->Before)
			{
				Out.Before.Add(Id.ToString(EGuidFormats::DigitsLower));
			}
			for (const FGuid& Id : Order->After)
			{
				Out.After.Add(Id.ToString(EGuidFormats::DigitsLower));
			}
		}
		return true;
	}

	bool Create(const Env::FClassDesc& Description, uint64 InstanceId, UObject& InOuter,
	            TUniquePtr<Env::IModInstance>& Out, FString& OutError) override
	{
		Out.Reset();
		OutError.Reset();
		UObject* Outer = &InOuter;
		if (!IsInGameThread() || bClosed || !InstanceId || !IsValid(Outer))
		{
			OutError = TEXT("Invalid Blueprint activation.");
			return false;
		}
		const auto* Prepared = Classes.Find(Description.ClassId);
		if (!Prepared || Description.ExecutorId != GetId() || Description.Scope != Prepared->Description.Scope ||
		    !Description.Entry.Equals(Prepared->Description.Entry, ESearchCase::CaseSensitive) ||
		    !Description.ParentTypeId.Equals(Prepared->Description.ParentTypeId, ESearchCase::CaseSensitive) ||
		    !MatchesOverrides(Prepared->Overrides, Description.Callbacks))
		{
			OutError = TEXT("Blueprint activation differs from preparation: ") + Description.ClassId;
			return false;
		}
		UClass* Class = Prepared->Class.Get();
		auto* World = Cast<UWorld>(Outer);
		const bool bWorld = Description.Scope == Env::EScope::World;
		// Reinstancing or World teardown can invalidate a prepared class between
		// activations. Never switch to a replacement class via a soft-path lookup.
		if (!IsValid(Class) || Class->HasAnyClassFlags(CLASS_NewerVersionExists | CLASS_Abstract | CLASS_Deprecated) ||
		    !Class->GetPathName().Equals(Description.Entry, ESearchCase::CaseSensitive) ||
		    Class->GetSuperClass() != Env::FindParent(Description.ParentTypeId, Description.Scope) ||
		    (bWorld ? !World || World->bIsTearingDown : !Cast<UGameInstance>(Outer)))
		{
			OutError = TEXT("Expired Blueprint class or mismatched host Outer: ") + Description.Entry;
			return false;
		}
		UObject* Object = NewObject<UObject>(Outer, Class, NAME_None, RF_Transient);
		if (!IsValid(Object) || Object->GetOuter() != Outer || Object->GetClass() != Class)
		{
			OutError = TEXT("Could not create Blueprint instance: ") + Description.Entry;
			return false;
		}
		Out = MakeInstance(*Object, *Prepared, Notification);
		return true;
	}

	void Close() override
	{
		check(IsInGameThread());
		bClosed = true;
		Classes.Reset();
		Notification = {};
	}

private:
	FModLoadNotification Notification;
	TMap<FString, FPreparedClass> Classes;
	bool bClosed = false;
};
} // namespace Mod::BP

/** @brief Registers a factory, never shared execution state. ModEnv owns the
 * factory lease.
 */
class FModBPModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		using namespace Mod;
		bRegistered = Env::RegisterExecutor({BP::ExecutorId, &BP::ValidateProgram,
		                                    []() -> TUniquePtr<Env::IModExecutor>
		                                    { return MakeUnique<BP::FBlueprintExecutor>(); }});
		if (!bRegistered)
		{
			UE_LOG(LogTemp, Error, TEXT("Cannot register the ModBP executor factory."));
		}
	}

	bool SupportsDynamicReloading() override
	{
		return false;
	}

	void ShutdownModule() override
	{
		if (bRegistered && !Mod::Env::UnregisterExecutor(Mod::BP::ExecutorId))
		{
			UE_LOG(LogTemp, Fatal, TEXT("ModBP cannot unload with active leases."));
		}
		bRegistered = false;
	}

private:
	bool bRegistered = false;
};

IMPLEMENT_MODULE(FModBPModule, ModBP)
