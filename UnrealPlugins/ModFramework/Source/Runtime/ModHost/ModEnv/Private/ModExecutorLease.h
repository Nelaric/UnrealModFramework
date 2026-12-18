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

/** @brief Collects owned descriptors and borrowed payloads in declaration
 * order for one backend.
 */
struct FExecutorInput
{
	/// Common key of every class and file below.
	FExecutorId Id;
	/** @brief Private copies ensure no foreign implementations are exposed
	 * during callbacks.
	 */
	TArray<FClassDesc> Classes;
	/// Borrowed file contents remain pinned for the call.
	TArray<FProgramFileView> Files;

	/** @brief Retain common package facts and expose only this backend's program.
	 * @param Source Unfiltered view owned by the host.
	 * @return Borrowed view valid until the group or source is released.
	 */
	FProgramView View(const FProgramView& Source) const
	{
		return {Source.ModId, Classes, Files, Source.Assets, Source.Notification};
	}
};

/** @brief Partition implementations and files before calling module code.
 * @param Program Package pinned by admission or by the open session.
 * @param Out Receives one group per executor, in first-use order.
 * @param Error Failure detail.
 * @return False on invalid IDs, ownerless files or duplicate paths.
 */
bool GroupPrograms(const FProgramView& Program, TArray<FExecutorInput>& Out, FString& Error);

/** @brief Validate all required backends before mounting any content.
 * @param Program Unmounted declarations and verified bytes.
 * @param Error Failure detail.
 * @return False if any backend is missing or rejects its input.
 */
bool ValidatePrograms(const FProgramView& Program, FString& Error);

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
	 * @param Id Registered backend to acquire.
	 * @param Program Approved program description borrowed during preparation.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False on missing or inconsistent registration or backend failure.
	 * The caller must discard failed leases with the rest of the opening.
	 */
	bool Prepare(const FExecutorId& Id, const FProgramView& Program, FString& OutError);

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
