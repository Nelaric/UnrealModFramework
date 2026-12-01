// Copyright (c) 2026 Nelaric Contributors
#pragma once

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "UObject/StrongObjectPtr.h"

class UGameInstance;
class UWorld;

namespace Mod::Tests
{
class INFRASTRUCTURE_API FTestWorld
{
public:
	explicit FTestWorld(bool bWithGameInstance = false);
	~FTestWorld();
	FTestWorld(const FTestWorld&) = delete;
	FTestWorld& operator=(const FTestWorld&) = delete;

	UWorld& Get() const;
	UGameInstance* GetGameInstance() const;
	void Tick() const;
	void Close();

private:
	TStrongObjectPtr<UGameInstance> GameInstance;
	UWorld* World = nullptr;
};
} // namespace Mod::Tests

#endif
