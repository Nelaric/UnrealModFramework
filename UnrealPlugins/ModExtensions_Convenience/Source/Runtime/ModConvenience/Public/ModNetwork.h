// Copyright (c) 2026 Nelaric Contributors
/** @file ModNetwork.h
 * @brief Opt-in compatibility checks scoped to a GameInstance.
 */
#pragma once

#include "CoreMinimal.h"
#include <type_traits>

namespace Mod
{
/** @brief Login identity is map independent. The plan identifies the actual
 * loaded map.
 */
struct FModManifest
{
	/// UMF login option for the selected session.
	FString LoginOption;
	/// World package name without its PIE prefix.
	FString Map;
	/// Plan identity including the dynamic asset catalog.
	FString GameplayDigest;
	/// Published revisions indexed by persistent package identity.
	TMap<FString, FString> Packages;
};

/// A diagnostic code suitable for a game's compatibility UI.
struct FCompatibilityResult
{
	/// Empty on success.
	FString Error;
	/** @brief Reports whether the remote identity was accepted.
	 * @return True when compatibility checks passed.
	 */
	bool IsSuccess() const
	{
		return Error.IsEmpty();
	}
	/// Equivalent to IsSuccess().
	explicit operator bool() const
	{
		return IsSuccess();
	}
};

/** @brief Enables checks for subsequent UE connections, including after
 * travel.
 * @param Context GameInstance or object in its World.
 * @return True when the GameInstance can start checking connections.
 */
MODCONVENIENCE_API bool EnableNetworkHandshake(const UObject* Context);
/** @brief Stops starting checks on new connections. Does not re-admit
 * previously rejected peers.
 * @param Context GameInstance or object in its World.
 */
MODCONVENIENCE_API void DisableNetworkHandshake(const UObject* Context);
/** @brief Returns the pending login identity and, when ready, the World
 * manifest.
 * @param Context GameInstance or object in its World.
 * @return Local identity, with map and plan when ready.
 */
MODCONVENIENCE_API FModManifest GetManifest(const UObject* Context);
/** @brief Matches host and ordered Mod identity plus the gameplay plan when
 * supplied by the remote.
 * @param Context GameInstance or object in its World.
 * @param Remote Identity and optional World plan supplied by the peer.
 * @return Success or a mismatch diagnostic.
 */
MODCONVENIENCE_API FCompatibilityResult CheckCompatibility(const UObject* Context, const FModManifest& Remote);
/** @brief Adds a GameInstance-scoped listener. Use a weak callback if
 * capturing a UObject.
 * @param Context GameInstance or object in its World.
 * @param Callback Listener receiving the error string on the game thread.
 * @return Removal token, empty on invalid input.
 */
MODCONVENIENCE_API FDelegateHandle OnCompatibilityFailed(const UObject* Context,
                                                         TFunction<void(const FString&)> Callback);
/** @brief Removes a previously returned compatibility callback.
 * @param Context GameInstance or object in its World.
 * @param Handle Token returned when subscribing.
 */
MODCONVENIENCE_API void RemoveCompatibilityListener(const UObject* Context, FDelegateHandle Handle);

/** @brief Automatically skips callbacks after their owning object expires.
 * @tparam Owner UObject class owning the field or callback.
 * @tparam Method Game-thread member callback type.
 * @param Object Listener that receives compatibility errors.
 * @param Callback Method invoked on the game thread.
 * @return Removal token, empty on invalid input.
 */
template <class Owner, class Method>
FDelegateHandle OnCompatibilityFailed(Owner* Object, Method Callback)
    requires std::is_member_function_pointer_v<Method>
{
	return OnCompatibilityFailed(Object,
	                             [Weak = TWeakObjectPtr<Owner>(Object), Callback](const FString& Error)
	                             {
		                             if (Owner* Target = Weak.Get())
		                             {
			                             (Target->*Callback)(Error);
		                             }
	                             });
}
} // namespace Mod
