// Copyright (c) 2026 Nelaric Contributors
/** @file ModNetwork.h
 * @brief Opt-in compatibility checks scoped to a GameInstance.
 */
#pragma once

#include "CoreMinimal.h"
#include <type_traits>

namespace Mod
{
/// Login identity is map independent. The plan identifies the actual loaded map.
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
	/// Reports whether the remote identity was accepted.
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

/// Enables checks for subsequent UE connections, including after travel.
MODCONVENIENCE_API bool EnableNetworkHandshake(const UObject* Context);
/// Stops starting checks on new connections. Does not re-admit previously rejected peers.
MODCONVENIENCE_API void DisableNetworkHandshake(const UObject* Context);
/// Returns the pending login identity and, when ready, the World manifest.
MODCONVENIENCE_API FModManifest GetManifest(const UObject* Context);
/// Matches host and ordered Mod identity plus the gameplay plan when supplied by the remote.
MODCONVENIENCE_API FCompatibilityResult CheckCompatibility(const UObject* Context, const FModManifest& Remote);
/// Adds a GameInstance-scoped listener. Use a weak callback if capturing a UObject.
MODCONVENIENCE_API FDelegateHandle OnCompatibilityFailed(const UObject* Context,
                                                         TFunction<void(const FString&)> Callback);
/// Removes a previously returned compatibility callback.
MODCONVENIENCE_API void RemoveCompatibilityListener(const UObject* Context, FDelegateHandle Handle);

/// Automatically skips callbacks after their owning object expires.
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
