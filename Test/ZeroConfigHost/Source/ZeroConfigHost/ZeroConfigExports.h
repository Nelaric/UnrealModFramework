// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "ModExportMacros.h"
#include "Subsystems/WorldSubsystem.h"

#include "ZeroConfigExports.generated.h"

UCLASS(MinimalAPI)
class UZeroConfigExports final : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	MOD_EXPORT_API()
	int32 GetCount() const;

	MOD_EXPORT_HOOK()
	int32 ChangeCount(int32 Delta);

	MOD_EXPORT_EVENT()
	void CountChanged(int32 Count);

private:
	int32 Count = 0;
};
