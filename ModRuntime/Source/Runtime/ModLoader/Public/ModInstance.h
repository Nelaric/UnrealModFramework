// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstance.h
 * @brief Defines the runtime identity and state of a mounted Mod.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "Engine/GameInstance.h"
#include "UObject/Object.h"

#include "ModInstance.generated.h"

namespace Mod
{
/** @brief Supplies the World of a synchronous callback to a GameInstance Mod.
 * @details A null World scopes the callback to GameInstance-only operations.
 * The previous context is restored when the call exits on the Game Thread.
 */
class MODLOADER_API FScopedModWorld final
{
public:
	/** @brief Scopes a persistent instance to the callback World.
	 * @param Instance Persistent instance, when the receiver is a Mod.
	 * @param World World binding, or null for a GameInstance callback.
	 */
	FScopedModWorld(const UObject* Instance, UWorld* World);
	/// Restores the previous callback context.
	~FScopedModWorld();
	/// A callback context cannot be copied.
	FScopedModWorld(const FScopedModWorld&) = delete;
	/** @brief Deletes assignment of a callback context.
	 * @return Reference to the scope in the deleted signature.
	 */
	FScopedModWorld& operator=(const FScopedModWorld&) = delete;

private:
	const UObject* Owner = nullptr;
	TOptional<TWeakObjectPtr<UWorld>> Previous;
};
} // namespace Mod

/// Blueprint payload describing the outcome of one Mod mount attempt.
USTRUCT(BlueprintType)
struct MODLOADER_API FModLoadNotification
{
	GENERATED_BODY()

	/// The identity read from the archive, when available.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Lifecycle")
	FString ModId;

	/// The version read from the archive, when available.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Lifecycle")
	FString Version;

	/// Name of the archive or of the directory that could not be scanned.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Lifecycle")
	FString InputName;

	/// Whether the mount succeeded or was already present.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Lifecycle")
	bool bSucceeded = false;

	/// Whether the exact archive was already present before this operation.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Lifecycle")
	bool bAlreadyMounted = false;

	/// Whether the result came from the configured startup scan.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Lifecycle")
	bool bStartup = false;

	/// Stable ModLoader error code, zero on success.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Lifecycle")
	int32 ErrorCode = 0;

	/// Failure reason supplied by ModLoader.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Lifecycle")
	FString Reason;
};

/** @brief Host-created entry point for one Mod lifecycle instance.
 * @details World-scoped instances use their assigned World. Legacy
 * instances use the World of their owning GameInstance.
 *
 * @par Threading
 * Lifecycle and binding operations run on the Game Thread.
 */
UCLASS(Abstract, BlueprintType, Blueprintable, MinimalAPI, meta = (DontUseGenericSpawnObject))
class UModInstance : public UObject
{
	GENERATED_BODY()

public:
	/** @brief Assigned World or the owning GameInstance World, when available.
	 * @return World result for world.
	 */
	MODLOADER_API UWorld* GetWorld() const override;

	/** @brief Returns this instance's active package ID on the game thread.
	 * @return The package ID, or an empty string outside the active lifetime.
	 */
	MODLOADER_API FString GetModId() const;

	/** @brief Acquires a host-approved world provider on the game thread.
	 * @param TypeId Stable identity of the requested provider.
	 * @param Signature The caller's generated calling table signature.
	 * @param OutContext Receives the session-owned context token.
	 * @param OutObject Receives the non-owning provider token.
	 * @return True when the host authorized and issued both tokens.
	 * @details Use the tokens within the issuing World and active binding.
	 */
	MODLOADER_API bool AcquireWorldAPI(FName TypeId, const TCHAR* Signature, uint64& OutContext, uint64& OutObject);

	/** @brief Resolves a host API table query on the game thread.
	 * @param Module Owning module in the generated SDK contract.
	 * @param Symbol Published query name in that module.
	 * @return A borrowed address valid while the host publishes the query,
	 * or null off the Game Thread or when the query is unavailable.
	 */
	static MODLOADER_API void* ResolveHostAPI(const char* Module, const char* Symbol);

	/** @brief Acquires a declared cross-Mod service on the game thread.
	 * @param ServiceId A service required by the owning package.
	 * @param TypeId The generated service interface.
	 * @param Signature The caller's generated table signature.
	 * @param OutContext Receives a context owned by this Mod instance.
	 * @param OutObject Receives the revocable service token.
	 * @return True when the service is available and authorized.
	 * @details Use the tokens only for this caller and World. Revocation or
	 * teardown can invalidate the binding before the provider is destroyed.
	 */
	MODLOADER_API bool AcquireModService(FName ServiceId, FName TypeId, const TCHAR* Signature, uint64& OutContext,
	                                     uint64& OutObject);

public:
	/** @brief Reports a mount result on the Game Thread.
	 * @param Result Completed startup or manual load attempt.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mod|Lifecycle",
	          meta = (DisplayName = "On Mod Load Completed"))
	MODLOADER_API void ExecuteOnModLoadCompleted(const FModLoadNotification& Result);
	/** @brief Executes the on mod load completed implementation for the mod
	 * instance.
	 * @param Result Result record associated with the operation.
	 */
	virtual void ExecuteOnModLoadCompleted_Implementation(const FModLoadNotification& Result)
	{
		OnModLoadCompleted(Result);
	}

	/// Notifies the instance while its package content is still mounted.
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mod|Lifecycle",
	          meta = (DisplayName = "On Mod Before Unload"))
	MODLOADER_API void ExecuteOnModBeforeUnload();
	/// Executes the on mod before unload implementation for the mod instance.
	virtual void ExecuteOnModBeforeUnload_Implementation()
	{
		OnModBeforeUnload();
	}

	/// Dispatches registration while the World plan is preparing.
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mod|Lifecycle",
	          meta = (DisplayName = "On Mod Register"))
	MODLOADER_API void ExecuteOnModRegister();
	/// Executes the on mod register implementation for the mod instance.
	virtual void ExecuteOnModRegister_Implementation()
	{
		OnModRegister();
	}

	/// Dispatches binding after the World's providers have registered.
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mod|Lifecycle", meta = (DisplayName = "On Mod Bind"))
	MODLOADER_API void ExecuteOnModBind();
	/// Executes the on mod bind implementation for the mod instance.
	virtual void ExecuteOnModBind_Implementation()
	{
		OnModBind();
	}

	/// Releases resources specific to a World while its cleanup context is active.
	UFUNCTION(BlueprintNativeEvent, Category = "Mod|Lifecycle", meta = (DisplayName = "On Mod World Closing"))
	MODLOADER_API void ExecuteOnModWorldClosing();
	virtual void ExecuteOnModWorldClosing_Implementation()
	{
	}

	/// Resolves a declared service within the caller's World.
	using FAcquireModService = bool (*)(UModInstance&, FName, FName, const TCHAR*, uint64&, uint64&);
	/** @brief Installs the Game Thread service resolver. Null clears the bridge.
	 * @param Acquire Acquire supplied for the current operation.
	 */
	static MODLOADER_API void SetServiceBridge(FAcquireModService Acquire);
	/// Issues API bindings within the authorized caller's World.
	using FAcquireWorldAPI = bool (*)(UModInstance&, FName, const TCHAR*, uint64&, uint64&);
	/// Looks up a published host query by module and symbol.
	using FResolveHostAPI = void* (*)(const char*, const char*);
	/// Revokes API bindings issued to one lifecycle instance.
	using FRevokeWorldAPIs = void (*)(UModInstance&);
	/** @brief Installs the framework's World API bridges on the Game Thread.
	 * @param Acquire Provider binding resolver, or null to clear it.
	 * @param Resolve Host query lookup, or null to clear it.
	 * @param Revoke Binding revocation callback, or null to clear it.
	 */
	static MODLOADER_API void SetHostAPIBridge(FAcquireWorldAPI Acquire, FResolveHostAPI Resolve,
	                                           FRevokeWorldAPIs Revoke);

	/** @brief Assigns the World identity used during extension preparation.
	 * @pre Call on the Game Thread before dispatching lifecycle callbacks.
	 * @param Instance Host-created lifecycle instance to associate.
	 * @param World World owning the plan and issued bindings.
	 * @param ModId Package identity for registration and authorization.
	 */
	static MODLOADER_API void SetExtensionWorld(UModInstance& Instance, UWorld& World, FString ModId);
	/** @brief Associates the package ID for this GameInstance session.
	 * @param ModId Active package identity.
	 */
	MODLOADER_API void SetExtensionGameInstance(FString ModId);
	/// Releases a persistent instance after its Worlds have drained.
	MODLOADER_API void ReleaseExtensionGameInstance();
	/** @brief Clears this instance's timers and latent actions.
	 * @param World World owning the timers and latent actions.
	 */
	MODLOADER_API void ClearExtensionWorldActions(UWorld& World);
	/** @brief Calls registration before the World plan becomes ready.
	 * @pre Call on the Game Thread.
	 */
	MODLOADER_API void RegisterExtensions();
	/** @brief Calls binding once provider registration has finished.
	 * @pre Call on the Game Thread.
	 */
	MODLOADER_API void BindExtensions();
	/** @brief Clears timers, latent actions and bindings for this World.
	 * @param bNotify Whether to notify a registered instance before cleanup.
	 * @details For a live identity, notification precedes cleanup. Releasing
	 * an instance without a World identity has no effect.
	 * @pre Call on the Game Thread.
	 */
	MODLOADER_API void ReleaseExtensions(bool bNotify = true);

protected:
	/** @brief Receives the result of a load operation on the game thread.
	 * @param Result The completed startup or manual mount result.
	 * @details Call Super::OnModLoadCompleted to dispatch the Blueprint event.
	 */
	virtual void OnModLoadCompleted(const FModLoadNotification& Result)
	{
		ReceiveModLoadCompleted(Result);
	}

	/** @brief Blueprint event for a completed Mod load.
	 * @param Result The mount result passed to the C++ entry point.
	 */
	UFUNCTION(BlueprintImplementableEvent, Category = "Mod|Lifecycle",
	          meta = (DisplayName = "On Mod Load Completed (Legacy)"))
	MODLOADER_API void ReceiveModLoadCompleted(const FModLoadNotification& Result);

	/** @brief Releases game state and references before this Mod is unloaded.
	 * @details The framework calls this on the Game Thread while the Mod's
	 * content is still mounted. Call Super::OnModBeforeUnload to dispatch
	 * the legacy Blueprint event.
	 */
	virtual void OnModBeforeUnload()
	{
		ReceiveModBeforeUnload();
	}

	/// Blueprint event dispatched before this Mod's content is unloaded.
	UFUNCTION(BlueprintImplementableEvent, Category = "Mod|Lifecycle",
	          meta = (DisplayName = "On Mod Before Unload (Legacy)"))
	MODLOADER_API void ReceiveModBeforeUnload();

	/// Registers this mod's extensions while its World is preparing.
	UFUNCTION(BlueprintImplementableEvent, Category = "Mod|Lifecycle",
	          meta = (DisplayName = "On Mod Register (Legacy)"))
	MODLOADER_API void ReceiveModRegister();

	/// Registers compiled C++ extensions before the World is ready.
	virtual void OnModRegister()
	{
		ReceiveModRegister();
	}

	/// Acquires declared services after all providers register.
	UFUNCTION(BlueprintImplementableEvent, Category = "Mod|Lifecycle", meta = (DisplayName = "On Mod Bind (Legacy)"))
	MODLOADER_API void ReceiveModBind();

	/// Binds compiled C++ consumers after all providers are registered.
	virtual void OnModBind()
	{
		ReceiveModBind();
	}

private:
	friend class UModLifecycleSubsystem;
	/// Handles revoke world ap is for the mod instance.
	void RevokeWorldAPIs();
};
