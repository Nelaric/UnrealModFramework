// Copyright (c) 2026 Nelaric Contributors
// Per-environment Blueprint preparation and per-scope receiver construction.
#include "ModBPInternal.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModLoader.h"
#include "Modules/ModuleManager.h"

namespace Mod::BP
{
namespace
{
// Game Thread only. An activation can re-enter the host for a different scope.
FScopedActivation* Activation = nullptr;
} // namespace

FScopedActivation::FScopedActivation(UObject& Outer) : Previous(nullptr)
{
	check(IsInGameThread());
	Owner = &Outer;
	Previous = Activation;
	Activation = this;
}

FScopedActivation::~FScopedActivation()
{
	check(IsInGameThread() && Activation == this);
	Activation = Previous;
}

UObject* FScopedActivation::FindInstance(uint64 InstanceId) const
{
	if (!IsInGameThread() || Activation != this)
	{
		return nullptr;
	}
	const auto* Object = Created.Find(InstanceId);
	return Object ? Object->Get() : nullptr;
}

/// Owns verified classes and a content lease. Only ModEnv owns the instances.
class FBlueprintExecutor final : public Env::IModExecutor
{
public:
	Env::EExecutorKind GetKind() const override
	{
		return Env::EExecutorKind::Blueprint;
	}

	bool Prepare(const Env::FProgramView& Program, FString& OutError) override
	{
		OutError.Reset();
		if (!IsInGameThread() || bClosed || Package || Program.ModId.IsEmpty())
		{
			OutError = TEXT("Blueprint preparation requires a new executor on the Game Thread.");
			return false;
		}
		auto Lease = Loader::IModLoaderModule::Get().PinMountedPackage(Program.ModId);
		if (!Lease || !Lease->ModId.Equals(Program.ModId, ESearchCase::CaseSensitive))
		{
			OutError = TEXT("Cannot pin mounted Blueprint package: ") + Program.ModId;
			return false;
		}

		// Reject the entire set before loading any class. Distinct implementations
		// of one SDK parent are independent and are never indexed by that parent.
		TSet<FString> Ids;
		TSet<FString> Paths;
		for (const auto& Description : Program.Classes)
		{
			if (Description.Kind != GetKind())
			{
				continue;
			}
			if (Description.ClassId.IsEmpty() || Ids.Contains(Description.ClassId) ||
			    Paths.Contains(Description.Entry) ||
			    !Lease->Implementations.ContainsByPredicate(
			        [&](const Loader::FModImplementation& Record)
			        {
				        return Record.ExecutorKind == TEXT("Blueprint") &&
				               Record.ClassId.Equals(Description.ClassId, ESearchCase::CaseSensitive) &&
				               Record.Entry.Equals(Description.Entry, ESearchCase::CaseSensitive) &&
				               Record.ParentTypeId.Equals(Description.ParentTypeId, ESearchCase::CaseSensitive);
			        }))
			{
				OutError = TEXT("Duplicate or undeclared Blueprint implementation: ") + Description.ClassId;
				return false;
			}
			if (!AdmitEntry(*Lease, Description, OutError))
			{
				return false;
			}
			Ids.Add(Description.ClassId);
			Paths.Add(Description.Entry);
		}
		if (Ids.IsEmpty())
		{
			OutError = TEXT("The program contains no Blueprint implementations.");
			return false;
		}

		TMap<FString, FPreparedClass> Prepared;
		for (const auto& Description : Program.Classes)
		{
			if (Description.Kind == GetKind() &&
			    !PrepareClass(Description, Prepared.Add(Description.ClassId), OutError))
			{
				return false;
			}
		}
		Package = MoveTemp(Lease);
		Classes = MoveTemp(Prepared);
		return true;
	}

	bool Create(const Env::FClassDesc& Description, uint64 InstanceId, TUniquePtr<Env::IModInstance>& Out,
	            FString& OutError) override
	{
		Out.Reset();
		OutError.Reset();
		if (!IsInGameThread() || !Package || !Activation || !InstanceId || Activation->Created.Contains(InstanceId))
		{
			OutError = TEXT("Missing Blueprint activation or invalid instance ID.");
			return false;
		}
		FScopedActivation& Scope = *Activation;
		UObject* Outer = Scope.Owner.Get();
		const auto* Prepared = Classes.Find(Description.ClassId);
		if (!Prepared || Description.Kind != GetKind() || Description.Scope != Prepared->Description.Scope ||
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
		    Class->GetSuperClass() != FindParent(Description.ParentTypeId, Description.Scope) ||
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
		Out = MakeInstance(*Object, *Prepared, *Package);
		Scope.Created.Add(InstanceId, Object);
		return true;
	}

	void Close() override
	{
		check(IsInGameThread());
		bClosed = true;
		Classes.Reset();
		Package.Reset();
	}

private:
	TSharedPtr<const Loader::FMountedPackage> Package;
	TMap<FString, FPreparedClass> Classes;
	bool bClosed = false;
};
} // namespace Mod::BP

/** @brief Registers a factory, never shared execution state. ModEnv owns the
 * factory lease.
 */
class FModBPModule final : public Mod::Env::IBlueprintRuntime
{
public:
	UClass* FindParent(const FString& ParentTypeId, Mod::Env::EScope Scope) const override
	{
		return Mod::BP::FindParent(ParentTypeId, Scope);
	}

	TUniquePtr<Mod::Env::IBlueprintActivation> BeginActivation(UObject& Outer) const override
	{
		return MakeUnique<Mod::BP::FScopedActivation>(Outer);
	}

	bool IsCurrentOwner(const UObject* Owner) const override
	{
		return Mod::BP::IsCurrentOwner(Owner);
	}
	bool Next(UObject& Owner, FString& OutError) const override
	{
		return Mod::BP::Next(Owner, OutError);
	}

	void StartupModule() override
	{
		using namespace Mod;
		if (!Env::RegisterExecutor(Env::EExecutorKind::Blueprint, []() -> TUniquePtr<Env::IModExecutor>
		                           { return MakeUnique<BP::FBlueprintExecutor>(); }))
		{
			UE_LOG(LogTemp, Fatal, TEXT("Cannot register the ModBP executor factory."));
		}
	}

	bool SupportsDynamicReloading() override
	{
		return false;
	}

	void ShutdownModule() override
	{
		Mod::Env::UnregisterExecutor(Mod::Env::EExecutorKind::Blueprint);
	}
};

IMPLEMENT_MODULE(FModBPModule, ModBP)
