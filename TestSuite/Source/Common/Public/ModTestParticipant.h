// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestParticipant.h
 * @brief Defines a fixture participant in the test World.
 * @details Part of the TestSuite Common module.
 */
#pragma once
#include "ModInstance.h"
#include "ModTestParticipant.generated.h"

/// A concrete Mod lifecycle owner for extension-subsystem component tests.
UCLASS()
class COMMON_API UModTestParticipant final : public UModInstance
{
	GENERATED_BODY()
};
