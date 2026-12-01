// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "UObject/Object.h"

#include "ModTestTypes.generated.h"

UCLASS(MinimalAPI)
class UModTestObject : public UObject
{
	GENERATED_BODY()
};

USTRUCT()
struct COMMON_API FModTestPayload
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Count = 0;

	UPROPERTY()
	double Amount = 0.0;
};
