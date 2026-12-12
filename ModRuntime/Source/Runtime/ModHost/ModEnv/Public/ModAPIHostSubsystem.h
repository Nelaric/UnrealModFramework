// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPIHostSubsystem.h
 * @brief Owns API providers, caller grants, and scope resolution.
 * @details Part of the ModEnv module.
 */
#pragma once

#include "ModAPINative.h"
#include "Delegates/Delegate.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "ModAPIHostSubsystem.generated.h"

class UModInstance;
struct FModExtensionSession;
struct FModExtensionWorld;

namespace Mod::Loader
{
enum class ELoadOrigin : uint8;
struct FLoadResult;
struct FMountedPackage;
struct FPackageSelection;
} // namespace Mod::Loader

namespace Mod::API
{
/// An authorized caller and its generated player service binding.
struct FLocalPlayerCaller
{
	/// Revocable caller identity.
	FCaller Caller;
	/// Binding suitable for the generated view factory.
	FObjectBinding Binding;
	/// Context and scope tokens for a native client.
	FNativeContext Native;
};

/// A world-scoped caller and the native tokens for one authorized provider.
struct FWorldCaller
{
	/// Revocable identity owned by the host.
	FCaller Caller;
	/// Context and scope tokens owned by the caller.
	FNativeContext Native;
	/// Object token for the selected provider.
	uint64 Object = 0;
};

/// Selects the world provider and exact permissions for an authorized mod.
struct FWorldAPIGrant
{
	/// World containing the registered provider.
	UWorld* World = nullptr;
	/// Permission identifiers approved by the host.
	TSet<FName> Permissions;
};
} // namespace Mod::API

/// Owns the generated API registry for one game instance.
UCLASS(MinimalAPI)
class UModAPIHostSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** @brief Registers a live world provider on the game thread.
	 * @param TypeId Generated type to expose.
	 * @param Instance Game-owned instance, ready to receive calls.
	 * @return A registration to retain until the provider is removed.
	 */
	MODENV_API TModResult<Mod::API::FRegistration> RegisterWorldProvider(FName TypeId, UObject* Instance);

	/** @brief Issues a caller and provider token on the game thread.
	 * @param World The active world of the caller.
	 * @param TypeId The registered provider type.
	 * @param Signature The generated calling table signature.
	 * @param Permissions Exact permissions granted by the host.
	 * @return Caller and tokens, or a binding error.
	 */
	MODENV_API TModResult<Mod::API::FWorldCaller> OpenWorldCaller(UWorld* World, FName TypeId, const TCHAR* Signature,
	                                                              TSet<FName> Permissions);

	/// Handles a game-thread request for a mounted mod's native API caller.
	DECLARE_DELEGATE_RetVal_TwoParams(TModResult<Mod::API::FWorldAPIGrant>, FAuthorizeWorldCaller, const UModInstance&,
	                                  FName);

	/** @brief Sets the Mod authorization policy on the game thread.
	 * @param Policy Delegate that selects World and permissions. An unbound
	 * delegate restores authorization through the World extension plan.
	 * @post Existing Mod callers and their bindings are revoked.
	 */
	MODENV_API void SetWorldCallerPolicy(FAuthorizeWorldCaller Policy);

	/** @brief Binds a generated local-player service.
	 * @param Player The local player in this game instance.
	 * @param TypeId The generated type identity.
	 * @param Signature The generated table signature.
	 * @param Permissions The host-approved permissions.
	 * @return The caller, binding and native tokens, or an error.
	 * @details World cleanup or a player-controller change revokes the
	 * player scope. Reopen the binding for the new player context.
	 */
	MODENV_API TModResult<Mod::API::FLocalPlayerCaller>
	OpenLocalPlayer(ULocalPlayer* Player, FName TypeId, const TCHAR* Signature, TSet<FName> Permissions);

	/** @brief Binds a typed local-player service.
	 * @tparam T The exported subsystem type.
	 * @param Player The local player in this game instance.
	 * @param Permissions The host-approved permissions.
	 * @return The caller, binding and native tokens, or an error.
	 */
	template <class T>
	TModResult<Mod::API::FLocalPlayerCaller> OpenLocalPlayer(ULocalPlayer* Player, TSet<FName> Permissions)
	{
		using FTraits = Mod::API::TBindingTraits<T>;
		return OpenLocalPlayer(Player, FTraits::TypeId(), FTraits::Signature, MoveTemp(Permissions));
	}

	/** @brief Revokes one caller and all of its bindings.
	 * @param Caller The identity issued by this subsystem.
	 * @return Success or a lifecycle error.
	 */
	MODENV_API TModResult<void> RevokeCaller(const Mod::API::FCaller& Caller);

	/** @brief Starts the Mod session for this GameInstance on the Game Thread.
	 * @param Selection Enabled, required and pinned archives for the session.
	 * @param Grants Exact capability overrides for the selected Mods.
	 * @param OutError Diagnostic if startup or selection fails.
	 * @return Whether the selected Mods completed GameInstance startup.
	 * @details World preparation reuses this set. For explicit package
	 * selection, call this before opening the first World.
	 * @failure Pending profile or startup assets leave the session unpinned.
	 * Retry after the loader publishes completion.
	 */
	MODENV_API bool StartExtensionSession(const Mod::Loader::FPackageSelection& Selection,
	                                      const TMap<FString, TSet<FName>>& Grants, FString& OutError);

	/** @brief Releases the selected Mod set on the game thread.
	 * @return Whether all extension Worlds have drained and the set can change.
	 */
	MODENV_API bool EndExtensionSession();

public:
	/** @brief Validates service offers before a GameInstance is available.
	 * @param Package Admitted package advertising the services.
	 * @param OutError Diagnostic for a missing type or signature.
	 * @return True when every service matches the generated host catalog.
	 */
	static bool ValidateServiceOffers(const Mod::Loader::FMountedPackage& Package, FString& OutError);

	/** @brief Initializes the API registry and binds its lifecycle callbacks.
	 * @param Collection Collection supplied for the current operation.
	 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/// Releases generated registrations and lifecycle callbacks.
	virtual void Deinitialize() override;
	/** @brief Authorizes a World API caller using policy or the live plan.
	 * @param Mod Active lifecycle instance in this GameInstance.
	 * @param TypeId Published provider type.
	 * @param Signature Expected generated table signature.
	 * @return A scoped caller with native tokens, or an authorization error.
	 * @details A live matching caller may be reused. Policy must select
	 * the same World as the requesting Mod.
	 */
	TModResult<Mod::API::FWorldCaller> AuthorizeWorldCaller(UModInstance& Mod, FName TypeId, const TCHAR* Signature);
	/** @brief Revokes calls bound to a Mod instance.
	 * @param Mod Instance whose callers are revoked.
	 * @param World Scope to revoke, or null for all Worlds of the instance.
	 * @pre Call on the Game Thread.
	 */
	void RevokeModCallers(UModInstance& Mod, const UWorld* World = nullptr);
	/** @brief Gives callers access to the GameInstance's API registry.
	 * @return A borrowed registry, or nullptr if unavailable.
	 * @details The registry is valid until subsystem shutdown.
	 */
	MODENV_API Mod::API::FRegistry* GetRegistry() const
	{
		return Registry.Get();
	}
	/** @brief Obtains the scope for a live World in this GameInstance.
	 * @param World World owned by this GameInstance.
	 * @return A scope valid until World cleanup, or a lifecycle error.
	 */
	MODENV_API TModResult<Mod::API::FScope> FindOrOpenWorldScope(UWorld* World);

private:
	friend struct FModExtensionWorld;

	/** @brief Issues a scoped caller for an active World.
	 * @param World World requesting access to this GameInstance's registry.
	 * @param ModId Identity whose grant restrictions apply to the caller.
	 * @return The caller or an error if the registry is unavailable.
	 */
	TModResult<Mod::API::FCaller> CreateModCaller(const FModExtensionWorld& World, const FString& ModId);

	/// Single GameInstance session shared by all Worlds in ModEnv.
	TSharedPtr<FModExtensionSession> ExtensionSession;
	/// Startup notification retained until GameInstance teardown.
	FDelegateHandle LoadCompletionHandle;
	/// This instance joined while a different profile was being prepared.
	bool bAwaitingProfileSession = false;

	/// Provides player scope support for the generated API and extension runtime.
	struct FPlayerScope
	{
		/// Weak Unreal object reference for the world in the player scope.
		TWeakObjectPtr<UWorld> World;
		/// Records the scope selected for the player scope.
		Mod::API::FScope Scope;
		/// Handle retained to remove the controller changed callback.
		FDelegateHandle ControllerChanged;
		/// Lookup table for providers maintained by the player scope.
		TMap<FName, Mod::API::FRegistration> Providers;
	};

	/** @brief Binds an explicitly granted caller to a World API provider.
	 * @param World World whose extension or API state is being accessed.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param Permissions Permission names made available to this caller's scope.
	 * @return Result containing the world caller or an API error.
	 */
	TModResult<Mod::API::FWorldCaller> OpenWorldCallerWithPermissions(UWorld* World, FName TypeId,
	                                                                  const TCHAR* Signature,
	                                                                  TOptional<TSet<FName>> Permissions);
	/** @brief Binds a caller to the API scope for one local player.
	 * @param Player Player supplied for the current operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param Permissions Permissions supplied for the current operation.
	 * @return Result containing the local player caller or an API error.
	 */
	TModResult<Mod::API::FLocalPlayerCaller> OpenLocalPlayerWithPermissions(ULocalPlayer* Player, FName TypeId,
	                                                                        const TCHAR* Signature,
	                                                                        TOptional<TSet<FName>> Permissions);
	/** @brief Opens the player scope used by the mod API host subsystem.
	 * @param Player Player supplied for the current operation.
	 * @param World World whose extension or API state is being accessed.
	 * @return Result containing the player scope or an API error.
	 */
	TModResult<FPlayerScope*> OpenPlayerScope(ULocalPlayer* Player, UWorld* World);
	/** @brief Releases the API scope associated with a departing local player.
	 * @param Player Player supplied for the current operation.
	 */
	void CloseLocalPlayer(ULocalPlayer* Player);
	/** @brief Handles the world cleanup notification for the mod API host
	 * subsystem.
	 * @param World World whose extension or API state is being accessed.
	 * @param bSessionEnded Whether to apply the session ended behavior.
	 * @param bCleanupResources Whether to apply the cleanup resources behavior.
	 */
	void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
	/** @brief Retires the caller scope and providers held for a local player.
	 * @param Player Weak reference to the player used by the operation.
	 * @param Entry Player scope supplied to the mod API host subsystem.
	 */
	void ReleasePlayerScope(const TWeakObjectPtr<ULocalPlayer>& Player, const FPlayerScope& Entry);
	void OnModLoadCompleted(Mod::Loader::ELoadOrigin Origin, const FString& Path,
	                        TConstArrayView<Mod::Loader::FLoadResult> Results);
	void StartDefaultExtensionSession();

	/// Owned registry released with the mod API host subsystem.
	TUniquePtr<Mod::API::FRegistry> Registry;
	/// Collection of types tracked by the mod API host subsystem.
	TArray<Mod::API::FRegistration> Types;
	/// Weak Unreal object reference for the worlds in the mod API host subsystem.
	TMap<TWeakObjectPtr<UWorld>, Mod::API::FScope> Worlds;
	/// Weak Unreal object reference for the players in the mod API host subsystem.
	TMap<TWeakObjectPtr<ULocalPlayer>, FPlayerScope> Players;
	/// Shared world caller policy state used by the mod API host subsystem.
	TSharedPtr<const FAuthorizeWorldCaller> WorldCallerPolicy;
	/// Identifies a provider within one World.
	using FWorldProviderKey = TPair<TWeakObjectPtr<const UWorld>, FName>;
	/// Stores issued callers by lifecycle instance, World, and provider.
	TMap<TWeakObjectPtr<UModInstance>, TMap<FWorldProviderKey, Mod::API::FWorldCaller>> ModCallers;
};
