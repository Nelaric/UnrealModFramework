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
	/** @brief Look up a Blueprint receiver created during this activation.
	 * @param InstanceId Environment identity supplied at creation.
	 * @return Borrowed receiver or null for an unknown identity.
	 */
	virtual UObject* FindInstance(uint64 InstanceId) const = 0;
};

/** @brief Native Blueprint operations used by the host without linking the
 * executor back into ModEnv.
 */
class IBlueprintRuntime : public IModuleInterface
{
public:
	/** @brief Look up the Blueprint module without loading it during teardown.
	 * @return Borrowed Blueprint backend or null if unavailable.
	 */
	static IBlueprintRuntime* Find()
	{
		return FModuleManager::GetModulePtr<IBlueprintRuntime>(TEXT("ModBP"));
	}

	/** @brief Resolve the published direct Blueprint parent for a declared
	 * scope.
	 * @param ParentTypeId SDK parent identity from the approved class.
	 * @param Scope Lifetime required by the declaration.
	 * @return Borrowed parent class or null if the type cannot be resolved for
	 * this scope.
	 */
	virtual UClass* FindParent(const FString& ParentTypeId, EScope Scope) const = 0;
	/** @brief Collect newly activated receivers under a shared outer.
	 * @param Outer GameInstance or World borrowed through receiver collection.
	 * @return Owned activation scope that restores any enclosing activation
	 * when destroyed.
	 */
	virtual TUniquePtr<IBlueprintActivation> BeginActivation(UObject& Outer) const = 0;
	/** @brief Check the active Blueprint call before allowing receiver access.
	 * @param Owner Candidate registration object.
	 * @return True if the innermost active Blueprint call belongs to Owner.
	 */
	virtual bool IsCurrentOwner(const UObject* Owner) const = 0;
	/** @brief Continue the current wrapping hook on behalf of a Blueprint
	 * receiver.
	 * @param Owner Receiver requesting its active On continuation.
	 * @param OutError Reason the chain could not be entered or completed.
	 * @return True if the continuation succeeded.
	 */
	virtual bool Next(UObject& Owner, FString& OutError) const = 0;
};

/// Protocol admission belongs to the same backend that will link the program.
class IWasmRuntime : public IModuleInterface
{
public:
	/** @brief Look up the WASM module without starting it during teardown.
	 * @return Borrowed WASM backend or null if unavailable.
	 */
	static IWasmRuntime* Find()
	{
		return FModuleManager::GetModulePtr<IWasmRuntime>(TEXT("ModWASM"));
	}

	/** @brief Check the declared protocol against the backend that links the
	 * program.
	 * @param Version SDK ABI version declared by the package.
	 * @param ImportModule Guest import namespace required by that ABI.
	 * @return True if this host can execute the requested protocol.
	 */
	virtual bool SupportsProgram(uint32 Version, const FString& ImportModule) const = 0;
};
} // namespace Mod::Env
