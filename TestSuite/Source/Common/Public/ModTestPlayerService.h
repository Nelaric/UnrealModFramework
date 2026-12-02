// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestPlayerService.h */
#pragma once
#include "Subsystems/LocalPlayerSubsystem.h"
#include "ModTestPlayerService.generated.h"
/// Local player subsystem used to verify player-scoped service bindings.
UCLASS()
class COMMON_API UModTestPlayerService : public ULocalPlayerSubsystem
{
	GENERATED_BODY()
};
