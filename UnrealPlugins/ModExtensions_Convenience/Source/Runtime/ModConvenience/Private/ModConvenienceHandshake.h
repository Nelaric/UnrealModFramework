// Copyright (c) 2026 Nelaric Contributors
/** @file ModConvenienceHandshake.h
 * @brief Owner-only exchange for the plan of the newly loaded map.
 */
#pragma once

#include "GameFramework/Actor.h"

#include "ModConvenienceHandshake.generated.h"

/// Only spawned for a remote controller whose initial login was checked.
UCLASS(Transient, NotPlaceable)
class AModConvenienceHandshake final : public AActor
{
	GENERATED_BODY()

public:
	AModConvenienceHandshake();
	void Start(const FString& Map, const FString& Digest);

private:
	UFUNCTION(Client, Reliable)
	void ClientCheck(const FString& Map, const FString& Digest);

	UFUNCTION(Server, Reliable)
	void ServerReply(const FString& Digest);

	void Reject(const FString& Reason);
	void Expired();

	FString Expected;
	FTimerHandle Deadline;
};
