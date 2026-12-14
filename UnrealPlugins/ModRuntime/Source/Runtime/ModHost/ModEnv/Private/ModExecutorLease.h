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

	/** @brief Acquire the requested kind and prepare its program.
	 * @param Kind Registered backend to acquire.
	 * @param Program Approved program description borrowed during preparation.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False on missing or inconsistent registration or backend failure.
	 * The caller must discard failed leases with the rest of the opening.
	 */
	bool Prepare(EExecutorKind Kind, const FProgramView& Program, FString& OutError);

	/** @brief Borrow the prepared executor until the owning environment closes.
	 * @return The executor owned by this live lease.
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
