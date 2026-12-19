// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstanceSubSystem.h
 * @brief Exposes loaded Mod instances through a runtime subsystem.
 * @details Part of the ModEnv module.
 */
#pragma once

#include "ModInstance.h"

#include "ModInstanceSubSystem.generated.h"

/// An independently authored global service for the game session.
UCLASS(Abstract, BlueprintType, Blueprintable, MinimalAPI, meta = (DontUseGenericSpawnObject))
class UModInstanceSubSystem : public UModInstance
{
	GENERATED_BODY()
};
