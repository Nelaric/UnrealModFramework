// Copyright (c) 2026 Nelaric Contributors
/** @file ModMultiplayerSubsystem.h
 * @brief Game-thread preflight and recovery for ModManagement.
 * @details The game owns transport, travel, save migration and the final FModNetworkHandshake.
 */
#pragma once

#include "Containers/Map.h"
#include "ModMultiplayerManifest.h"
#include "ModProvider.h"
#include "ModUpdatesSubsystem.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Templates/SharedPointer.h"

#include "ModMultiplayerSubsystem.generated.h"

class ULocalPlayer;

namespace Mod::Extension
{
struct FModSaveSnapshot;
}

namespace Mod::Management
{
struct FMultiplayerSync;
}

/// Fired once for an accepted synchronization while this instance is live. The report is borrowed.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FModMultiplayerSyncFinished, const FModMultiplayerReport&, Report);

/** @brief Prepares one game instance for a game-owned connection or save restore.
 * @details Call on the game thread. Synchronization can install packages and change the
 * active profile. It preserves existing version locks, unrelated packages and save bytes.
 * Dedicated instances automatically process configured server requirements without a player.
 */
UCLASS(MinimalAPI, BlueprintType)
class UModMultiplayerSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** @brief Captures mounted GUID packages with exact versions for exchange.
	 * @param Requirements Host participation overrides. Unlisted mounts are Required.
	 * @return A snapshot excluding v5 packages. Add any unmounted client requirements separately.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer", meta = (AutoCreateRefTerm = "Requirements"))
	MODMANAGEMENT_API FModMultiplayerManifest
	GetMountedManifest(const TMap<FGuid, EModMultiplayerRequirement>& Requirements) const;

	/** @brief Writes schemaVersion, mods and optional allowedProviders as bounded JSON.
	 * @validation Rejects invalid requirements, duplicate identities and unsupported schemas.
	 * @failure Returns false, clears Json and describes the problem in Error.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API bool EncodeManifest(const FModMultiplayerManifest& Manifest, FString& Json, FString& Error) const;

	/** @brief Decodes untrusted lobby data without performing I/O or resolving provider names.
	 * @validation Accepts only schema fields and validates the same constraints as EncodeManifest.
	 * @failure Returns false with Error and leaves Manifest unchanged.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API bool DecodeManifest(const FString& Json, FModMultiplayerManifest& Manifest, FString& Error) const;

	/** @brief Compares the expected requirements with a peer's exact mounted versions.
	 * @param Role Side represented by Peer. Only Expected determines which entries are required.
	 * @return A report without local resolution or downloads. Invalid inputs set Error.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API FModMultiplayerReport ComparePeer(const FModMultiplayerManifest& Expected,
	                                                  const FModMultiplayerManifest& Peer,
	                                                  EModMultiplayerRole Role) const;

	/** @brief Checks local installations, locks and mounts for Role without changing them.
	 * @return A report with Error on invalid input or disabled multiplayer synchronization.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API FModMultiplayerReport Preflight(const FModMultiplayerManifest& Manifest,
	                                                EModMultiplayerRole Role) const;

	/** @brief Reads a local extension save and reports missing or mismatched packages.
	 * @pre Source is a game-selected local file path.
	 * @return Read or validation errors in Error. Referenced optional packages become required.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Recovery")
	MODMANAGEMENT_API FModMultiplayerReport PreflightSave(const FString& Source) const;

	/** @brief Inspects an in-memory save without migrating or retaining payloads.
	 * @validation Delegates snapshot validation and reference requirements to FModExtensionSave.
	 * @return The same report as PreflightSave, including unresolved legacy IDs.
	 */
	MODMANAGEMENT_API FModMultiplayerReport PreflightSnapshot(const Mod::Extension::FModSaveSnapshot& Snapshot) const;

	/** @brief Starts local acquisition and activation for a game-approved manifest.
	 * @param Player Local account, or null for a headless session.
	 * @param Role Local participation side.
	 * @param bIncludeOptional Also try to restore advisory entries on this side.
	 * @return True when queued. Rejection returns false with Error and starts no work.
	 * @sideeffects Installs missing releases and enables matching packages through ModManagement.
	 * Exact releases may require a new profile pin. Dependencies follow the acquisition queue's
	 * local policy. Manifest provider restrictions apply to directly requested packages.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API bool Synchronize(ULocalPlayer* Player, const FModMultiplayerManifest& Manifest,
	                                  EModMultiplayerRole Role, bool bIncludeOptional, FString& Error);

	/** @brief Queues recovery from a local save using the same rules as PreflightSave.
	 * @pre Source is a game-selected local path. Player may be null for a server.
	 * @return True when queued. On rejection Error describes the cause.
	 * @post The game must still call FModExtensionSave::Admit and perform any migrations.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Recovery")
	MODMANAGEMENT_API bool RestoreSave(ULocalPlayer* Player, const FString& Source, bool bIncludeOptional,
	                                 FString& Error);

	/** @brief Reads [ModManagement] ServerManifest and repeated ServerMods from GGameIni.
	 * @details ServerManifest is a local JSON file, relative to the project or absolute.
	 * Each ServerMods value is Guid[,Version[,Requirement]]. Empty versions follow compatible
	 * releases. MultiplayerAllowedProviders restricts local sources independently of the file.
	 * @failure Returns false with Error on file, syntax or combined manifest errors.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API bool ReadServerManifest(FModMultiplayerManifest& Manifest, FString& Error) const;

	/** @brief Reloads configured server requirements and queues headless synchronization.
	 * @details Unversioned managed packages follow the update switches and existing profile pins.
	 * @return True when queued. No configured manifest or a busy instance returns false with Error.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API bool SynchronizeServer(FString& Error);

	/// Requests cancellation of the current operation. Committed installations remain available.
	UFUNCTION(BlueprintCallable, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API bool CancelSync();

	/// True between queue acceptance and completion, including dedicated startup preparation.
	UFUNCTION(BlueprintPure, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API bool IsSyncing() const;

	/// Returns the last terminal report, including startup errors emitted before listener registration.
	UFUNCTION(BlueprintPure, Category = "Mods|Multiplayer")
	MODMANAGEMENT_API FModMultiplayerReport GetLastSyncReport() const;

	/// Observe this event before connecting, starting a server session or restoring a save.
	UPROPERTY(BlueprintAssignable, Category = "Mods|Multiplayer")
	FModMultiplayerSyncFinished OnSyncFinished;

	/// Initializes dependencies and schedules configured dedicated server work.
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	/// Cancels outstanding work and detaches the ticker before subsystem teardown.
	virtual void Deinitialize() override;

private:
	/// Checks the common schema, field limits, unique GUIDs, roles and canonical versions.
	static bool ValidateManifest(const FModMultiplayerManifest& Manifest, FString& Error);

	/// Resolves a local report for a network or save target, independent of the network switch.
	FModMultiplayerReport InspectLocal(const FModMultiplayerManifest& Manifest, EModMultiplayerRole Role) const;

	/// Accepts one preflight report and schedules work after the current call stack returns.
	bool BeginSync(ULocalPlayer* Player, FModMultiplayerReport Report, EModMultiplayerRole Role,
	               bool bIncludeOptional, FString& Error);

	/// Advances the current job on the core ticker. Returns false once the report has been published.
	bool TickSync(float DeltaTime);

	/// Prevents unattended acquisition from waiting indefinitely for interactive provider login.
	UFUNCTION()
	void HandleDownloadAction(FGuid RequestId, FName Provider, const FModProviderResult& Reason);

	/// Releases the startup gate for completed update requests owned by this server sync.
	UFUNCTION()
	void HandleServerUpdate(ULocalPlayer* Player, const FModUpdateResult& Result);

	/// One operation per game instance. Asynchronous callbacks retain only a weak reference.
	TSharedPtr<Mod::Management::FMultiplayerSync> Active;

	/// Terminal snapshot available to late subscribers.
	FModMultiplayerReport LastReport;

	/// Rejects new work outside the owning subsystem lifetime.
	bool bInitialized = false;
};
