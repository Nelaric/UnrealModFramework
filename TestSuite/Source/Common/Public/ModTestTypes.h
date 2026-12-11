// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestTypes.h
 * @brief Defines reflected object and payload types for API tests.
 * @details Part of the TestSuite Common module.
 */
#pragma once

#include "UObject/Object.h"

#include "ModTestTypes.generated.h"

/// Minimal UObject for Registry binding and service tests.
UCLASS(MinimalAPI)
class UModTestObject : public UObject
{
	GENERATED_BODY()
};

/// Reflected payload for copy and layout assertions.
USTRUCT()
struct COMMON_API FModTestPayload
{
	GENERATED_BODY()

	/// Signed integer field used in payload copy assertions.
	UPROPERTY()
	int32 Count = 0;

	/// Double-precision field used in payload copy assertions.
	UPROPERTY()
	double Amount = 0.0;
};
