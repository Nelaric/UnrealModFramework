// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "ModLoader.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "ModLifecycleSubsystem.generated.h"

class UModInstance;

USTRUCT()
struct FActiveModInstance
{
	GENERATED_BODY()

	FString ModId;

	UPROPERTY(Transient)
	TObjectPtr<UModInstance> Instance;
};

/** @brief Owns legacy Mod instances for one GameInstance.
 * @details Packages with extension declarations use World preparation.
 * PIE instances subscribe after their own map becomes ready.
 */
UCLASS(MinimalAPI)
class UModLifecycleSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	bool ShouldCreateSubsystem(UObject* Outer) const override;
	void Initialize(FSubsystemCollectionBase& Collection) override;
	void Deinitialize() override;
	/** @brief Looks up the package ID of an active legacy instance.
	 * @param Instance The lifecycle instance owned by this subsystem.
	 * @return A pointer valid until the active instance list changes, or
	 * nullptr after deactivation or for an instance owned elsewhere.
	 */
	const FString* FindModId(const UModInstance& Instance) const;

private:
	void SubscribeToLoader();
	void ActivateMountedPackages();
	void Activate(const Mod::Loader::FMountedPackage& Package);
	void Deactivate(const FString& ModId);
	void HandleBeforeUnload(const Mod::Loader::FMountedPackage& Package);
	void HandleLoadCompleted(Mod::Loader::ELoadOrigin Origin, const FString& Path,
	                         TConstArrayView<Mod::Loader::FLoadResult> Results);
	void DispatchResults(Mod::Loader::ELoadOrigin Origin, TConstArrayView<Mod::Loader::FLoadResult> Results);

#if WITH_EDITOR
	void HandlePIEMapReady(UGameInstance* GameInstance);
	FDelegateHandle PIEMapReadyHandle;
	bool bPIE = false;
#endif

	UPROPERTY(Transient)
	TArray<FActiveModInstance> Instances;
	TSet<FString> ActivatedModIds;
	FDelegateHandle CompletionHandle;
	FDelegateHandle BeforeUnloadHandle;
	bool bActive = false;
};
