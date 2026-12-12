// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPIObject.h
 * @brief Defines generated views and opaque object references.
 * @details Part of the ModAPICore module.
 */
#pragma once

#include "ModAPIResult.h"

namespace Mod::API
{
struct FBindingState;
struct FHostAccess;
struct FNativeAccess;
struct FViewFactory;
/** @brief Specialized by MHT with stable type and calling-table identities.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> struct TBindingTraits;

/** @brief An opaque, non-owning binding for a published object view.
 * @par Lifetime
 * Resolve the calling table on the Game Thread when using the binding.
 * Revoking the caller, scope or registration can invalidate the view.
 */
class MODAPICORE_API FObjectBinding
{
public:
	/** @brief Validates and reads the cached calling table on the game thread.
	 * @param TypeId Expected stable type identity.
	 * @param Signature Expected generated table signature.
	 * @return A borrowed table for this call, or a binding error.
	 */
	TModResult<const void*> ResolveCalls(FName TypeId, const TCHAR* Signature) const;
	/** @brief Copies this binding with an explicit borrowed lifetime.
	 * @param Lifetime Weak token for the period in which use is allowed.
	 * @return A borrowed binding, or an error if this view cannot be used.
	 * @details The borrowed binding retains the existing access rights.
	 */
	TModResult<FObjectBinding> Borrow(TWeakPtr<const uint8> Lifetime) const;

private:
	friend class FRegistry;
	friend struct FHostAccess;
	friend struct FNativeAccess;
	friend struct FViewFactory;
	/// Shared state state used by the object binding.
	TSharedPtr<FBindingState> State;
};

/// Constructs the generated specialization without exposing an object pointer.
struct FViewFactory
{
	/** @brief Constructs a typed view from an already authorized binding.
	 * @tparam T The source object type.
	 * @param Binding An opaque binding established by the host.
	 * @return The corresponding generated view.
	 */
	template <class T> static auto Make(FObjectBinding Binding);
	/** @brief Copies the opaque binding from a generated view.
	 * @tparam T Generated view type that grants this factory binding access.
	 * @param View Authorized view whose binding is to be published.
	 * @return A binding with the same registry authority and access rights.
	 */
	template <class T> static FObjectBinding GetBinding(const T& View)
	{
		return View.Binding;
	}
};
} // namespace Mod::API

/** @brief The primary template has no API; MHT supplies closed
 * specializations.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> class FModRuntimeObject;

template <class T> auto Mod::API::FViewFactory::Make(FObjectBinding Binding)
{
	return FModRuntimeObject<T>(MoveTemp(Binding));
}
