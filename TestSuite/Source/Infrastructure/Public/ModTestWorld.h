// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestWorld.h
 * @brief Owns the test World used by runtime integration cases.
 * @details Part of the TestSuite integration infrastructure.
 */
#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "UObject/StrongObjectPtr.h"

class UGameInstance;
class UWorld;

namespace Mod::Tests
{
/// Owns a temporary World and an optional standalone GameInstance.
class INFRASTRUCTURE_API FTestWorld
{
public:
	/** @brief Creates a temporary Game World on the game thread.
	 * @param bWithGameInstance Whether to initialize a standalone GameInstance.
	 */
	explicit FTestWorld(bool bWithGameInstance = false);

	/// Closes the fixture and releases its World and GameInstance.
	~FTestWorld();

	/// Disallows copying the owner of a test World.
	FTestWorld(const FTestWorld&) = delete;

	/// Disallows assigning ownership of another fixture's World.
	FTestWorld& operator=(const FTestWorld&) = delete;

	/// Returns the live World. Call before closing the fixture.
	UWorld& Get() const;

	/// Returns the owned GameInstance or nullptr when there is none.
	UGameInstance* GetGameInstance() const;

	/// Advances the live World by one step of 1/60 of a second.
	void Tick() const;

	/** @brief Stops extensions and releases the World and GameInstance.
	 *
	 * @details Closing an already closed fixture has no effect.
	 */
	void Close();

private:
	TStrongObjectPtr<UGameInstance> GameInstance;
	UWorld* World = nullptr;
};
} // namespace Mod::Tests

#endif
