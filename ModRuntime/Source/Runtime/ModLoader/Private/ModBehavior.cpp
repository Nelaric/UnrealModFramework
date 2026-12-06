// Copyright (c) 2026 Nelaric Contributors
#include "ModBehavior.h"

#include "Engine/LatentActionManager.h"
#include "Engine/World.h"
#include "TimerManager.h"

UWorld* UModBehavior::GetWorld() const
{
	return bReleased ? nullptr : Cast<UWorld>(GetOuter());
}

void UModBehavior::ReleaseBehavior()
{
	UWorld* World = GetWorld();
	bReleased = true;
	if (World)
	{
		World->GetLatentActionManager().RemoveActionsForObject(this);
		World->GetTimerManager().ClearAllTimersForObject(this);
	}
}
