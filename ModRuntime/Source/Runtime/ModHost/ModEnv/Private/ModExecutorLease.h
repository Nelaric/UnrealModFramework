// Copyright (c) 2026 Nelaric Contributors
/** @file ModExecutorLease.h
 * @brief Pins a registered ModEnv factory while its backend can run code.
 */
#pragma once

#include "ModEnv.h"

DECLARE_LOG_CATEGORY_EXTERN(LogModEnv, Log, All);

namespace Mod::Env::Private
{
struct FFactorySlot;

/// Single-use Game Thread lease held in backend preparation order.
class FExecutorLease final
{
public:
	/// Start without an acquired registration.
	FExecutorLease() = default;
	/** @brief Close and destroy even a partially prepared backend before
	 * unpinning its factory.
	 */
	~FExecutorLease();
	FExecutorLease(const FExecutorLease&) = delete;
	FExecutorLease& operator=(const FExecutorLease&) = delete;

	/** @brief Pin the registered factory and prepare its executor on the Game
	 * Thread.
	 * @param Kind Backend required by the package.
	 * @param Program Borrowed package view for backend preparation.
	 * @param OutError Reason for missing or inconsistent registration or
	 * backend failure.
	 * @return True if the executor is ready. Discard failed leases with the
	 * rest of the opening.
	 */
	bool Prepare(EExecutorKind Kind, const FProgramView& Program, FString& OutError);

	/** @brief Access the executor after successful preparation.
	 * @return Borrowed executor valid until the owning environment closes.
	 */
	IModExecutor& Get() const
	{
		return *Executor;
	}

private:
	/// Stable module slot, pinned before invoking external factory code.
	FFactorySlot* Slot = nullptr;
	/// Owned exclusively by this environment.
	TUniquePtr<IModExecutor> Executor;
};
} // namespace Mod::Env::Private
