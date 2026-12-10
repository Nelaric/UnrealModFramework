// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestPlayerService.h
 * @brief Defines the player-scoped service used by API tests.
 * @details Part of the TestSuite Common module.
 */
#pragma once
#include "Subsystems/LocalPlayerSubsystem.h"
#include "ModTestPlayerService.generated.h"
/// Local player subsystem used to verify player-scoped service bindings.
UCLASS()
class COMMON_API UModTestPlayerService : public ULocalPlayerSubsystem
{
	GENERATED_BODY()
};
