// Copyright (c) 2026 Nelaric Contributors
/** @file ModExecutorModules.h
 * @brief Host services implemented by the language modules alongside their
 * registered factories.
 * @details Borrow only on the Game Thread. A lookup never starts a module
 * during teardown.
 */
#pragma once

#include "ModEnv.h"
#include "Modules/ModuleManager.h"

class UClass;
class UObject;

namespace Mod::Env
{
/** @brief Scoped view of Blueprint receivers created during one environment
 * activation.
 */
class IBlueprintActivation
{
public:
	/** @brief Restores any enclosing activation without taking ownership of its
	 * instances.
	 */
	virtual ~IBlueprintActivation() = default;
	/** @brief Look up a receiver created by this Blueprint activation.
	 * @param InstanceId ModEnv identifier assigned to the new receiver.
	 * @return The borrowed receiver for this instance, or null for an unknown
	 * ID.
	 */
	virtual UObject* FindInstance(uint64 InstanceId) const = 0;
};

/** @brief Native Blueprint operations used by the host without linking the
 * executor back into ModEnv.
 */
class IBlueprintRuntime : public IModuleInterface
{
public:
	/** @brief Query the Blueprint runtime without loading the module.
	 * @return The loaded Blueprint backend or null when unavailable.
	 */
	static IBlueprintRuntime* Find()
	{
		return FModuleManager::GetModulePtr<IBlueprintRuntime>(TEXT("ModBP"));
	}

	/** @brief Resolve the SDK parent for a declared Blueprint class.
	 * @param ParentTypeId Exported identity of the direct parent.
	 * @param Scope Lifetime required by the derived class.
	 * @return The published direct parent or null if this SDK type cannot be
	 * resolved.
	 */
	virtual UClass* FindParent(const FString& ParentTypeId, EScope Scope) const = 0;
	/** @brief Open a scoped collection of new Blueprint receivers.
	 * @param Outer Game instance or World that owns the receivers.
	 * @return A scope that borrows Outer until all newly activated receivers
	 * are collected.
	 */
	virtual TUniquePtr<IBlueprintActivation> BeginActivation(UObject& Outer) const = 0;
	/** @brief Check ownership of the current Blueprint frame.
	 * @param Owner Candidate receiver of the active call.
	 * @return Whether the innermost active Blueprint call belongs to Owner.
	 */
	virtual bool IsCurrentOwner(const UObject* Owner) const = 0;
	/** @brief Consume the current Blueprint hook continuation.
	 * @param Owner Receiver that owns the wrapping callback.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False with a diagnostic if the receiver cannot continue the
	 * current wrapping hook.
	 */
	virtual bool Next(UObject& Owner, FString& OutError) const = 0;
};

/// Protocol admission belongs to the same backend that will link the program.
class IWasmRuntime : public IModuleInterface
{
public:
	/** @brief Query the WASM runtime without starting a module.
	 * @return The loaded WASM backend or null when unavailable.
	 */
	static IWasmRuntime* Find()
	{
		return FModuleManager::GetModulePtr<IWasmRuntime>(TEXT("ModWASM"));
	}

	/** @brief Check the program's declared import contract.
	 * @param Version SDK wire ABI version declared by the program.
	 * @param ImportModule Module name used for the SDK imports.
	 * @return Whether the declared SDK ABI and import namespace can execute on
	 * this host.
	 */
	virtual bool SupportsProgram(uint32 Version, const FString& ImportModule) const = 0;
};
} // namespace Mod::Env
