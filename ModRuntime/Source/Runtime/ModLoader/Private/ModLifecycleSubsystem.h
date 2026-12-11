// Copyright (c) 2026 Nelaric Contributors
/** @file ModLifecycleSubsystem.h
 * @brief Owns mounted Mod instances for a game instance.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "ModLoader.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "ModLifecycleSubsystem.generated.h"

class UModInstance;

/// Provides active mod instance support for Mod loading and mounting.
USTRUCT()
struct FActiveModInstance
{
	GENERATED_BODY()

	/// Identifier used by the active mod instance to match the mod.
	FString ModId;

	/// Records the instance selected for the active mod instance.
	UPROPERTY(Transient)
	TObjectPtr<UModInstance> Instance;
};

/** @brief Owns package lifecycle instances for one GameInstance.
 * @details Packages with extension declarations use World preparation.
 * PIE instances subscribe after their own map becomes ready.
 */
UCLASS(MinimalAPI)
class UModLifecycleSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** @brief Determines whether the workflow should create subsystem.
	 * @param Outer Destination for the outer.
	 * @return True when the create subsystem condition holds.
	 */
	bool ShouldCreateSubsystem(UObject* Outer) const override;
	/** @brief Initializes the collection for the mod lifecycle subsystem.
	 * @param Collection Collection supplied for the current operation.
	 */
	void Initialize(FSubsystemCollectionBase& Collection) override;
	/// Releases the state and registrations owned by the mod lifecycle subsystem.
	void Deinitialize() override;
	/** @brief Looks up the package ID of an active package lifecycle instance.
	 * @param Instance The lifecycle instance owned by this subsystem.
	 * @return A pointer valid until the active instance list changes, or
	 * nullptr after deactivation or for an instance owned elsewhere.
	 */
	const FString* FindModId(const UModInstance& Instance) const;

private:
	/// Handles subscribe to loader for the mod lifecycle subsystem.
	void SubscribeToLoader();
	/// Handles activate mounted packages for the mod lifecycle subsystem.
	void ActivateMountedPackages();
	/** @brief Handles activate for the mod lifecycle subsystem.
	 * @param Package Package supplied for the current operation.
	 */
	void Activate(const Mod::Loader::FMountedPackage& Package);
	/** @brief Returns the deactivate associated with the mod lifecycle subsystem.
	 * @param ModId Identifier used to select the mod.
	 */
	void Deactivate(const FString& ModId);
	/** @brief Handles handle before unload for the mod lifecycle subsystem.
	 * @param Package Package supplied for the current operation.
	 */
	void HandleBeforeUnload(const Mod::Loader::FMountedPackage& Package);
	/** @brief Handles handle load completed for the mod lifecycle subsystem.
	 * @param Origin Origin supplied for the current operation.
	 * @param Path Filesystem path supplied as path for the mod lifecycle
	 * subsystem.
	 * @param Results Results supplied for the current operation.
	 */
	void HandleLoadCompleted(Mod::Loader::ELoadOrigin Origin, const FString& Path,
	                         TConstArrayView<Mod::Loader::FLoadResult> Results);
	/** @brief Dispatches the results for the mod lifecycle subsystem.
	 * @param Origin Origin supplied for the current operation.
	 * @param Results Results supplied for the current operation.
	 */
	void DispatchResults(Mod::Loader::ELoadOrigin Origin, TConstArrayView<Mod::Loader::FLoadResult> Results);

#if WITH_EDITOR
	/** @brief Handles handle PIE map ready for the mod lifecycle subsystem.
	 * @param GameInstance Game instance that owns the affected runtime state.
	 */
	void HandlePIEMapReady(UGameInstance* GameInstance);
	/// Handle retained to remove the PIE map ready callback.
	FDelegateHandle PIEMapReadyHandle;
	/// Flag consulted when handling b PIE in the mod lifecycle subsystem.
	bool bPIE = false;
#endif

	/// Collection of instances tracked by the mod lifecycle subsystem.
	UPROPERTY(Transient)
	TArray<FActiveModInstance> Instances;
	/// Collection of activated mod IDs tracked by the mod lifecycle subsystem.
	TSet<FString> ActivatedModIds;
	/// Handle retained to remove the completion callback.
	FDelegateHandle CompletionHandle;
	/// Handle retained to remove the before unload callback.
	FDelegateHandle BeforeUnloadHandle;
	/// Records whether the mod lifecycle subsystem is active.
	bool bActive = false;
};
