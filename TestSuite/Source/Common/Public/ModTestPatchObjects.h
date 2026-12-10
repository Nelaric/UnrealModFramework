// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestPatchObjects.h
 * @brief Defines reflected objects used by World patch tests.
 * @details Part of the TestSuite Common module.
 */
#pragma once
#include "Engine/DataAsset.h"
#include "GameFramework/Actor.h"
#include "ModTestPatchObjects.generated.h"
/// Records actor creation and destruction during patch tests.
UCLASS(Blueprintable)
class COMMON_API AModTestPatchActor : public AActor
{
	GENERATED_BODY()
public:
	/// Creates the root scene component for the patch actor.
	AModTestPatchActor();

	/// Records the actor's path after creation.
	virtual void PostActorCreated() override;

	/// Records the actor's path when it is destroyed.
	virtual void Destroyed() override;
};

/// Data asset used to observe property changes made by a patch.
UCLASS(BlueprintType)
class COMMON_API UModTestPatchData : public UDataAsset
{
	GENERATED_BODY()
public:
	/// Score read by the test after the patch is applied or removed.
	UPROPERTY(EditDefaultsOnly, Category = "Test") int32 Score = 37;
};
