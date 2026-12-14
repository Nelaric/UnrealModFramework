// Copyright (c) 2026 Nelaric Contributors
/** @file ModSdkDistribution.h
 * @brief Editor operations for copy-ready game SDK plugins in a trusted
 * local or mounted catalog.
 * @details Publishing and changing a project's pinned versions always
 * require an explicit action.
 */
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "ModSdkDistribution.generated.h"

/** @brief Author or game developer action. No action loads any plugin into
 * the running Editor.
 */
UENUM(BlueprintType)
enum class EModSdkAction : uint8
{
	/// Publish the selected bundle as a new immutable version.
	Publish,
	/** @brief Install the pinned release, or select and lock a compatible
	 * release on first use.
	 */
	Download,
	/** @brief Inspect project enablement, installed versions, compatibility and
	 * available updates without writing.
	 */
	Check,
	/** @brief Change the lock to a selected or newer compatible release and
	 * install it with its dependencies.
	 */
	Update,
	/// Resolve and write a reproducible version lock without installing files.
	Lock
};

/// An exact authoring dependency in the same SDK catalog.
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModSdkDependency
{
	GENERATED_BODY()

	/// Name of the required plugin, without .uplugin.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	FString PluginName;

	/// Required three-part SDK version.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	FString Version;
};

/** @brief Release descriptor stored next to Manifest.json and in the
 * author's Config/ModSDK.lock.json.
 */
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModSdkRelease
{
	GENERATED_BODY()

	/// Plugin name from the SDK bundle.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString PluginName;

	/// Exact SDK version.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString Version;

	/// Game project identifier from the bundle, independent of any Mod GUID.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString GameId;

	/// Game release this bundle targets.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString GameVersion;

	/// UE major, minor and patch version of the publishing Editor.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString EngineVersion;

	/// Platform of the SDK authoring Editor binaries.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString EditorPlatform;

	/// CPU architecture of the SDK authoring Editor binaries.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString EditorArchitecture;

	/** @brief Build ID from the SDK's editor record, checked against
	 * UnrealEditor.modules.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString EditorBuildId;

	/** @brief Direct requirements in a catalog release, resolved transitive
	 * requirements in a project lock.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	TArray<FModSdkDependency> DevelopmentDependencies;

	/** @brief Additional root dependencies selected by this project, retained
	 * across updates.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	TArray<FModSdkDependency> ProjectDependencies;
};

/// JSON and Blueprint inputs shared by Editor authoring and headless jobs.
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModSdkRequest
{
	GENERATED_BODY()

	/** @brief Target standalone .uproject. Empty selects the running project.
	 * Ignored for Publish.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	FString ProjectFile;

	/** @brief Trusted catalog root, local or mounted. May be empty for an
	 * offline project Check.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	FString CatalogDirectory;

	/** @brief Explicit copy-ready SDK directory containing Manifest.json and the
	 * .uplugin. Used only for Publish.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	FString BundleDirectory;

	/// Root SDK plugin. May be omitted when reading a lock or publishing a bundle.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	FString PluginName;

	/** @brief Exact version or empty for the lock (Download), installed SDK
	 * (Check) or latest compatible version.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	FString Version;

	/** @brief Target game release. Defaults to the current lock or installed
	 * SDK's game version.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	FString GameVersion;

	/** @brief Exact release dependencies for Publish, or additional project
	 * dependencies for selection and updates.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|SDK")
	TArray<FModSdkDependency> DevelopmentDependencies;
};

/** @brief Result of one explicit SDK action, including diagnostics for
 * incomplete author projects.
 */
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModSdkReport
{
	GENERATED_BODY()

	/** @brief Whether the requested action completed, including all required
	 * development plugins.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	bool bSuccess = false;

	/** @brief Actionable failure details. An incompatible Check also returns the
	 * observed versions.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString Error;

	/// Selected or inspected release with resolved development dependencies.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FModSdkRelease Release;

	/// Published catalog directory or project plugin directory.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString Directory;

	/// Previous plugin directories preserved when replacing a project's SDK files.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString BackupDirectory;

	/// Version pinned in the selected project, empty without a lock.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString LockedVersion;

	/// Installed root SDK version, empty when absent.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString InstalledVersion;

	/// Newest compatible version found when a catalog was supplied.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	FString AvailableVersion;

	/// The installed SDK is enabled explicitly or by its plugin descriptor.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	bool bReferenced = false;

	/// The selected bundle matches the requested game and the authoring Editor.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	bool bCompatible = false;

	/// A numerically newer compatible SDK exists in the supplied catalog.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	bool bUpdateAvailable = false;

	/// Required plugins absent, disabled or at a different version during Check.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|SDK")
	TArray<FModSdkDependency> MissingDependencies;
};

/** @brief Explicit synchronous operations for SDK publishers and standalone
 * author projects.
 */
UCLASS(MinimalAPI)
class UModSdkDistributionLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** @brief Runs a catalog or project action against copy-ready SDK plugins.
	 * @pre Call on the game thread with a trusted catalog. Close the target
	 * project before replacing loaded binaries.
	 * @validation Checks bundle manifests, platform, UE build, game version,
	 * references and dependency versions.
	 * @sideeffects Publish adds one immutable release. Lock writes only the
	 * lock. Download and Update stage plugins before replacing them, keep
	 * previous copies under Saved and commit the lock last. Check is read-only.
	 * @failure Returns diagnostics. On install failure the previous directories
	 * are restored where possible.
	 * @param Action Requested operation.
	 * @param Request Parameters for the current operation.
	 * @return Result of the requested SDK operation.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|SDK")
	static MODPUBLISHING_API FModSdkReport DistributeGameSDK(EModSdkAction Action, const FModSdkRequest& Request);
};
