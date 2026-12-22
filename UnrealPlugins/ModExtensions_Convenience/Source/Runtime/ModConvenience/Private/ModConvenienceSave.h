// Copyright (c) 2026 Nelaric Contributors
/** @file ModConvenienceSave.h
 * @brief Portable UE save envelope for game and per-Mod fields.
 */
#pragma once

#include "GameFramework/SaveGame.h"

#include "ModConvenienceSave.generated.h"

USTRUCT()
struct FModConvenienceValue
{
	GENERATED_BODY()

	UPROPERTY()
	FString Type;

	UPROPERTY()
	TArray<uint8> Bytes;
};

/** @brief The payload is a complete UE save, including the original save
 * class and custom versions.
 */
UCLASS()
class UModConvenienceSave final : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Format = 1;

	UPROPERTY()
	FString Release;

	UPROPERTY()
	FString Contract;

	UPROPERTY()
	TArray<FString> RequiredMods;

	UPROPERTY()
	TMap<FString, FModConvenienceValue> Fields;

	UPROPERTY()
	TArray<uint8> Payload;
};
