// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "Commandlets/Commandlet.h"
#include "ModInspectCookCommandlet.generated.h"

UCLASS()
class UModInspectCookCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
