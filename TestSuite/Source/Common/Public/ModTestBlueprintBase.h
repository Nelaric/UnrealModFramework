// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestBlueprintBase.h
 * @brief Defines Blueprint fixtures that expose test declarations.
 * @details Part of the TestSuite Common module.
 */
#pragma once
#include "GameFramework/Actor.h"
#include "ModTestBlueprintBase.generated.h"
/// Base actor for saved Blueprints that override or call native functions.
UCLASS(Blueprintable)
class COMMON_API AModTestBlueprintBase : public AActor
{
	GENERATED_BODY()
public:
	/**
	 * @brief Evaluates the input using the Blueprint override when present.
	 * @param Input Value supplied to the event.
	 * @return The override result, or the input for the native implementation.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "ModTest") int32 Evaluate(int32 Input) const;

	/**
	 * @brief Calls Compute through the generated native API view.
	 * @param Input Argument passed to Compute.
	 * @return The provider result, or MIN_int32 if the call fails.
	 */
	UFUNCTION(BlueprintPure, Category = "ModTest") int32 ReadNative(int32 Input) const;

	/**
	 * @brief Calls Compute on the object returned by the native API view.
	 * @param Input Argument passed to Compute.
	 * @return The provider result, or MIN_int32 if the call fails.
	 */
	UFUNCTION(BlueprintPure, Category = "ModTest") int32 ReadObjectView(int32 Input) const;
};
