// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "Commandlets/Commandlet.h"

#include "ZeroConfigBlueprintFixture.generated.h"

UCLASS()
class UZeroConfigBlueprintFixtureCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	UZeroConfigBlueprintFixtureCommandlet();
	int32 Main(const FString& Params) override;
};
