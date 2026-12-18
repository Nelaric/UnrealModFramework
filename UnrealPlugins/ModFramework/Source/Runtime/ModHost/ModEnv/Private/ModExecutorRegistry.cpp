// Copyright (c) 2026 Nelaric Contributors
// The Game Thread owns all executor registrations and their module lifetimes.
#include "ModEnv.h"

#include "ModExecutorLease.h"
#include "Misc/ScopeExit.h"

DEFINE_LOG_CATEGORY(LogModEnv);

namespace Mod::Env
{
namespace Private
{
/// Heap storage keeps all borrowed addresses stable through nested registration.
struct FFactorySlot
{
	FExecutorDescriptor Descriptor;
	uint64 Users = 0;
};

static TMap<FExecutorId, TUniquePtr<FFactorySlot>>& Registrations()
{
	static TMap<FExecutorId, TUniquePtr<FFactorySlot>> Slots;
	return Slots;
}

static FFactorySlot* FindFactory(const FExecutorId& Id, const FString& ModId, FString& Error)
{
	if (auto* Found = Registrations().Find(Id))
	{
		return Found->Get();
	}
	Error = ModId + TEXT(": missing executor '") + Id.ToString() + TEXT("'.");
	return nullptr;
}

bool GroupPrograms(const FProgramView& Program, TArray<FExecutorInput>& Out, FString& Error)
{
	Out.Reset();
	TMap<FExecutorId, int32> Groups;
	for (const FClassDesc& Class : Program.Classes)
	{
		if (!Class.ExecutorId.IsValid())
		{
			Error = Class.ClassId + TEXT(": invalid executor ID.");
			return false;
		}
		int32& Index = Groups.FindOrAdd(Class.ExecutorId, INDEX_NONE);
		if (Index == INDEX_NONE)
		{
			Index = Out.AddDefaulted();
			Out[Index].Id = Class.ExecutorId;
		}
		Out[Index].Classes.Add(Class);
	}
	TSet<TPair<int32, FString>> Paths;
	for (const FProgramFileView& File : Program.Files)
	{
		const int32* Owner = Groups.Find(File.ExecutorId);
		if (!Owner || File.Path.IsEmpty() || File.Bytes.Num() <= 0 || !File.Bytes.GetData())
		{
			Error = Program.ModId + TEXT(": empty or unowned program file ") + File.Path;
			return false;
		}
		bool bDuplicate = false;
		Paths.Add(TPair<int32, FString>(*Owner, File.Path.ToLower()), &bDuplicate);
		if (bDuplicate)
		{
			Error = Program.ModId + TEXT(": duplicate program file ") + File.Path;
			return false;
		}
		Out[*Owner].Files.Add(File);
	}
	return true;
}

bool ValidatePrograms(const FProgramView& Program, FString& Error)
{
	TArray<FExecutorInput> Inputs;
	if (!GroupPrograms(Program, Inputs, Error))
	{
		return false;
	}
	for (const FExecutorInput& Input : Inputs)
	{
		auto* Slot = FindFactory(Input.Id, Program.ModId, Error);
		if (!Slot)
		{
			return false;
		}
		// A validator can re-enter the registry before it returns.
		++Slot->Users;
		ON_SCOPE_EXIT
		{
			--Slot->Users;
		};
		Error.Reset();
		if (!Slot->Descriptor.Validate(Input.View(Program), Error))
		{
			Error = Program.ModId + TEXT(": ") + Input.Id.ToString() + TEXT(" rejected the program. ") + Error;
			return false;
		}
	}
	return true;
}

bool FExecutorLease::Prepare(const FExecutorId& Id, const FProgramView& Program, FString& OutError)
{
	Slot = FindFactory(Id, Program.ModId, OutError);
	if (!Slot)
	{
		return false;
	}
	// The lease covers all module code, including a failing factory and partial destruction.
	++Slot->Users;
	Executor = Slot->Descriptor.Factory();
	if (!Executor || Executor->GetId() != Id)
	{
		OutError = Program.ModId + TEXT(": invalid executor returned by factory ") + Id.ToString();
		return false;
	}
	if (!Executor->Prepare(Program, OutError))
	{
		if (OutError.IsEmpty())
		{
			OutError = Program.ModId + TEXT(": executor preparation failed for ") + Id.ToString();
		}
		return false;
	}
	OutError.Reset();
	return true;
}

FExecutorLease::~FExecutorLease()
{
	if (Executor)
	{
		Executor->Close();
		Executor.Reset();
	}
	if (Slot)
	{
		--Slot->Users;
	}
}
} // namespace Private

bool RegisterExecutor(FExecutorDescriptor Descriptor)
{
	if (!IsInGameThread() || !Descriptor.Id.IsValid() || Descriptor.Version != ExecutorVersion ||
	    !Descriptor.Validate || !Descriptor.Factory)
	{
		return false;
	}
	auto& Slots = Private::Registrations();
	if (Slots.Contains(Descriptor.Id))
	{
		UE_LOG(LogModEnv, Error, TEXT("Duplicate executor '%s'."), *Descriptor.Id.ToString());
		return false;
	}
	auto Slot = MakeUnique<Private::FFactorySlot>();
	Slot->Descriptor = MoveTemp(Descriptor);
	const FExecutorId Key = Slot->Descriptor.Id;
	Slots.Add(Key, MoveTemp(Slot));
	return true;
}

bool UnregisterExecutor(const FExecutorId& Id)
{
	if (!IsInGameThread())
	{
		return false;
	}
	auto& Slots = Private::Registrations();
	const auto* Slot = Slots.Find(Id);
	if (!Slot || (*Slot)->Users)
	{
		UE_LOG(LogModEnv, Error, TEXT("Cannot remove missing or active executor '%s'."), *Id.ToString());
		return false;
	}
	// Destroy plugin-owned functions outside the map in case their destructors register other factories.
	auto Removed = Slots.FindAndRemoveChecked(Id);
	return Removed.IsValid();
}
} // namespace Mod::Env
