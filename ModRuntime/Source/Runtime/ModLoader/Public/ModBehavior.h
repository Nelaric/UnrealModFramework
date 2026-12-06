// Copyright (c) 2026 Nelaric Contributors
/** @file ModBehavior.h */
#pragma once

#include "UObject/Object.h"

#include "ModBehavior.generated.h"

/// A Mod-owned behavior instance attached to its authorized World.
UCLASS(Abstract, BlueprintType, Blueprintable, MinimalAPI, meta = (DontUseGenericSpawnObject))
class UModBehavior : public UObject
{
	GENERATED_BODY()

public:
	/// Returns the World that owns the behavior instance.
	MODLOADER_API UWorld* GetWorld() const override;

protected:
	/// Registers generated Hook and Event overrides during World preparation.
	virtual void RegisterBehavior()
	{
	}

private:
	friend struct FModExtensionWorld;
	MODLOADER_API void ReleaseBehavior();
	bool bReleased = false;
};
