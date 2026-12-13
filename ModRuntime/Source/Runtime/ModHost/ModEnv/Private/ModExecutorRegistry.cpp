// Copyright (c) 2026 Nelaric Contributors
// The Game Thread owns all executor registrations and their module lifetimes.
#include "ModEnv.h"

#include "ModExecutorLease.h"

DEFINE_LOG_CATEGORY(LogModEnv);

namespace Mod::Env
{
namespace Private
{
/** @brief Slots never move, even when a factory registers another kind. */
struct FFactorySlot
{
	TFunction<TUniquePtr<IModExecutor>()> Factory;
	uint64 Users = 0;
};

static FFactorySlot* FindFactory(EExecutorKind Kind)
{
	static FFactorySlot Wasm;
	static FFactorySlot Blueprint;
	switch (Kind)
	{
	case EExecutorKind::Wasm:
		return &Wasm;
	case EExecutorKind::Blueprint:
		return &Blueprint;
	default:
		return nullptr;
	}
}

bool FExecutorLease::Prepare(EExecutorKind Kind, const FProgramView& Program, FString& OutError)
{
	FFactorySlot* Found = FindFactory(Kind);
	if (!Found || !Found->Factory)
	{
		OutError = FString::Printf(TEXT("%s: missing %s executor."), *Program.ModId,
		                           Kind == EExecutorKind::Wasm ? TEXT("WASM") : TEXT("Blueprint"));
		return false;
	}

	// The factory itself may reenter the registry, even before it returns a product.
	Slot = Found;
	++Slot->Users;
	Executor = Slot->Factory();
	if (!Executor || Executor->GetKind() != Kind)
	{
		OutError = Program.ModId + TEXT(": executor factory returned no executor or the wrong kind.");
		return false;
	}
	if (!Executor->Prepare(Program, OutError))
	{
		if (OutError.IsEmpty())
		{
			OutError = Program.ModId + TEXT(": executor preparation failed.");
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

bool RegisterExecutor(EExecutorKind Kind, TFunction<TUniquePtr<IModExecutor>()> Factory)
{
	if (!IsInGameThread() || !Factory)
	{
		return false;
	}
	Private::FFactorySlot* Slot = Private::FindFactory(Kind);
	if (!Slot || Slot->Factory)
	{
		return false;
	}
	Slot->Factory = MoveTemp(Factory);
	return true;
}

void UnregisterExecutor(EExecutorKind Kind)
{
	if (!IsInGameThread())
	{
		UE_LOG(LogModEnv, Error, TEXT("Mod executor removal requires the Game Thread."));
		return;
	}
	Private::FFactorySlot* Slot = Private::FindFactory(Kind);
	if (!Slot || !Slot->Factory)
	{
		return;
	}
	if (Slot->Users != 0)
	{
		UE_LOG(LogModEnv, Error, TEXT("Cannot unregister Mod executor kind %d while it is in use. Drain hosts first."),
		       static_cast<int>(Kind));
		return;
	}
	Slot->Factory = nullptr;
}
} // namespace Mod::Env
