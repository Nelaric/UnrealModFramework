// Copyright (c) 2026 Nelaric Contributors
#include "ModBehavior.h"

#include "Engine/LatentActionManager.h"
#include "Engine/World.h"
#include "TimerManager.h"

UWorld* UModBehavior::GetWorld() const
{
	return bReleased ? nullptr : Cast<UWorld>(GetOuter());
}

void UModBehavior::UnbindEvent(const FModExtensionToken& Token)
{
	UModExtensionLibrary::UnbindBehaviorEvent(*this, Token);
}

UObject* UModBehavior::GetBehaviorOwner() const
{
	return BoundContext ? BindingOwner.Get() : const_cast<UModBehavior*>(this);
}

bool UModBehavior::ResolveBehaviorTarget(FName TypeId, const TCHAR* Signature, uint64& Context, uint64& Object)
{
	Context = 0;
	Object = 0;
	if (!IsInGameThread() || !IsValid(this) || !GetWorld())
	{
		return false;
	}
	if (BoundContext)
	{
		const UObject* Owner = BindingOwner.Get();
		if (!Owner || Owner->GetWorld() != GetWorld())
		{
			return false;
		}
		Context = BoundContext;
		Object = BoundObject;
		return true;
	}
	FModPayloadObject Source;
	if (TypeId.IsNone() || !Signature || !UModExtensionLibrary::GetModBehaviorSource(*this, TypeId, Signature, Source))
	{
		return false;
	}
	Context = Source.Context;
	Object = Source.Object;
	return true;
}

bool UModBehavior::ResolveBehaviorArgument(UObject& Owner, UModBehavior& Argument, FName TypeId, const TCHAR* Signature,
                                           uint64& Context, uint64& Object)
{
	return Argument.GetBehaviorOwner() == &Owner && Argument.GetWorld() == Owner.GetWorld() &&
	       Argument.ResolveBehaviorTarget(TypeId, Signature, Context, Object);
}

UModBehavior* UModBehavior::MakeBoundBehavior(UClass* Class, UObject& Owner, uint64 Context, uint64 Object,
                                              bool bBorrowed)
{
	if (!IsInGameThread() || !Context || !Object || !IsValid(&Owner) || !IsValid(Class) ||
	    !Class->IsChildOf(StaticClass()) || !Class->HasAnyClassFlags(CLASS_Native) ||
	    Class->HasAnyClassFlags(CLASS_Abstract | CLASS_CompiledFromBlueprint))
	{
		return nullptr;
	}
	auto* Anchor = Cast<UModBehavior>(&Owner);
	UObject* Mod = Anchor ? Anchor->GetBehaviorOwner() : &Owner;
	UWorld* World = IsValid(Mod) ? Mod->GetWorld() : nullptr;
	if (!IsValid(World) || World->bIsTearingDown || Owner.GetWorld() != World)
	{
		return nullptr;
	}
	// Only host SDK view wrappers reach this path. Mod implementation objects belong to the executor.
	auto* Behavior = NewObject<UModBehavior>(World, Class, NAME_None, RF_Transient);
	Behavior->BindingOwner = Mod;
	Behavior->BoundContext = Context;
	Behavior->BoundObject = Object;
	Behavior->bBorrowedBinding = bBorrowed;
	return Behavior;
}

UModBehavior* UModBehavior::WrapBehaviorResult(UClass* Class, uint64 Context, uint64 Object)
{
	return MakeBoundBehavior(Class, *this, Context, Object, !BoundContext || bBorrowedBinding);
}

UModBehavior* UModBehavior::FindBoundBehavior(UClass* Class, UObject* Owner, FName Alias, FName TypeId,
                                              bool bPlayerProvider)
{
	if (!IsInGameThread() || !IsValid(Owner))
	{
		return nullptr;
	}
	auto* Behavior = Cast<UModBehavior>(Owner);
	UObject* Mod = Behavior ? Behavior->GetBehaviorOwner() : Owner;
	uint64 Context = 0;
	uint64 Object = 0;
	return IsValid(Mod) &&
	               UModExtensionLibrary::FindBehaviorObject(*Mod, Alias, TypeId, bPlayerProvider, Context, Object)
	           ? MakeBoundBehavior(Class, *Mod, Context, Object, false)
	           : nullptr;
}

int32 UModBehavior::BindBehaviorEvent(FName Id, const TCHAR* Signature, FName SourceType,
                                      const FModBehaviorEvent& Delegate, FModExtensionToken& Token)
{
	return UModExtensionLibrary::BindBehaviorEvent(*this, Id, Signature, SourceType, Delegate, Token);
}

void UModBehavior::ReleaseBehavior()
{
	// LIFETIME: Retain access to the World for cleanup after invalidating
	// future lookups through the behavior.
	UWorld* World = GetWorld();
	bReleased = true;
	if (World)
	{
		World->GetLatentActionManager().RemoveActionsForObject(this);
		World->GetTimerManager().ClearAllTimersForObject(this);
	}
}
