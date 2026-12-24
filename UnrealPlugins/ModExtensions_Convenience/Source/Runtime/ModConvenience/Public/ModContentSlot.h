// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentSlot.h
 * @brief Persistent game-thread asset bindings and their shared handles.
 */
#pragma once

#include "ModConvenienceTypes.h"

#include <concepts>
#include <functional>
#include <memory>

/// Type-independent operations shared with the Blueprint bindings.
namespace Mod::Convenience
{
struct FSlotBinding;

/// A writable location with a stable identity independent of its value.
struct FSlotTarget
{
	/// Weak component or object. Plain variables use Address instead.
	TWeakObjectPtr<UObject> Owner;
	/// Stable storage borrowed from a C++ caller until RemoveBind.
	const void* Address = nullptr;
	/// Identifies the property on the owner.
	FName Property;
	/// Optional material slot or parameter name.
	FName Name;
	/// Optional material element or custom accessor index.
	int32 Index = INDEX_NONE;
	/// Returns the actual target value on the game thread.
	TFunction<UObject*()> Read;
	/// Applies one selection and reports whether the target accepted it.
	TFunction<bool(UObject*)> Write;
	/// Restores additional state such as an inherited material override.
	TFunction<bool()> Restore;
	/// Detects a change to the layout of a dependent target.
	TFunction<bool()> NeedsUpdate;
};

/// Shared commands. A handle never keeps an unbound registration alive.
class MODCONVENIENCE_API FSlotHandle
{
public:
	/** @brief Reads the last selection without resolving it again.
	 * @return Selected object, original while waiting, or null.
	 */
	UObject* Get() const;
	/** @brief Reads the asset captured before the first installation.
	 * @return Original object or null.
	 */
	UObject* GetDefault() const;
	/** @brief Reads the current value directly from the target.
	 * @return Applied object or null.
	 */
	UObject* GetApplied() const;
	/** @brief Identifies the active provider.
	 * @return Mod ID, or empty for a host selection.
	 */
	FString GetModId() const;
	/** @brief Describes the choices from the last resolution.
	 * @return Candidate descriptions in precedence order.
	 */
	TArray<FString> GetCandidates() const;
	/** @brief Checks registration and target lifetime.
	 * @return True for a live binding on the game thread.
	 */
	bool IsBound() const;
	/** @brief Checks whether the World has resolved this slot.
	 * @return True after resolution while the selection is active.
	 */
	bool IsReady() const;
	/** @brief Checks the provenance of the current selection.
	 * @return True if a Mod supplies the selected asset.
	 */
	bool IsOverridden() const;
	/** @brief Compares the current target with the selected asset.
	 * @return True if a resolved selection is already applied.
	 */
	bool IsApplied() const;
	/** @brief Writes the current selection without emitting a notification.
	 * @return False for an invalid handle or rejected write.
	 */
	bool Apply() const;
	/** @brief Restores the original state without ending the binding.
	 * @return False for an invalid handle or rejected write.
	 */
	bool ApplyDefault() const;
	/** @brief Cancels pending notifications and invalidates every copy.
	 * @post The target retains its current value.
	 * @return True only for the first removal of a live binding.
	 */
	bool RemoveBind();

public:
	/// Creates an unbound handle.
	FSlotHandle() = default;
	/** @brief Borrows a registration owned by its World.
	 * @param InBinding Registration on the game thread.
	 */
	explicit FSlotHandle(const TSharedPtr<FSlotBinding>& InBinding) : Binding(InBinding)
	{
	}

private:
	/// Expires on replacement, explicit removal or World shutdown.
	TWeakPtr<FSlotBinding> Binding;
};

/// A deferred update receives a weak copy of the same binding.
using FSlotUpdate = TUniqueFunction<void(FSlotHandle)>;

/** @brief Installs a target in its active game World.
 * @param Target Accessors and identity, moved into the registration.
 * @param Type Asset class required by the target.
 * @param Id Logical content key.
 * @param Update Optional callback taking control of application.
 * @return Empty on invalid target, key, thread or World.
 */
MODCONVENIENCE_API FSlotHandle RegisterSlot(FSlotTarget Target, UClass* Type, FName Id, FSlotUpdate Update);
} // namespace Mod::Convenience

/// Public game-side content bindings.
namespace Mod
{
/** @brief A copyable handle to one explicitly removable binding.
 * @tparam T UObject asset type accepted by this slot.
 */
template <class T> class TContentSlot : public Convenience::FSlotHandle
{
public:
	/// Creates an empty slot for later assignment.
	TContentSlot() = default;
	/** @brief Reads the resolved selection.
	 * @return Current asset or null if disabled or unbound.
	 */
	T* Get() const
	{
		return Cast<T>(FSlotHandle::Get());
	}
	/** @brief Reads the original independently of the current selection.
	 * @return Default asset or null.
	 */
	T* GetDefault() const
	{
		return Cast<T>(FSlotHandle::GetDefault());
	}
	/** @brief Reads the target, including game changes since the last write.
	 * @return Actual asset or null.
	 */
	T* GetApplied() const
	{
		return Cast<T>(FSlotHandle::GetApplied());
	}

public:
	/** @brief Wraps a registration made for this asset class.
	 * @param Handle Registration returned by the shared binding service.
	 */
	explicit TContentSlot(Convenience::FSlotHandle Handle) : FSlotHandle(MoveTemp(Handle))
	{
	}
};

/** @brief A typed location produced by an adapter.
 * @tparam T Class returned by the reader and accepted by the writer.
 */
template <class T> struct TContentTarget
{
	/// Accessors and identity transferred at bind time.
	Convenience::FSlotTarget Access;
	/// Resolved at the adapter definition, where the asset is complete.
	UClass* AssetClass = T::StaticClass();
};

namespace Convenience
{
/** @brief Matches the declared parameters without implicit conversions.
 * @tparam Fn Decayed callback type.
 * @tparam Args Permitted parameters of the callback.
 */
template <class Fn, class... Args>
concept CSlotSignature = std::is_convertible_v<Fn, void (*)(Args...)> || requires {
	static_cast<void (Fn::*)(Args...)>(&Fn::operator());
} || requires { static_cast<void (Fn::*)(Args...) const>(&Fn::operator()); };
} // namespace Convenience

/** @brief Accepts a void callback with exactly one supported call form.
 * @tparam Callback Function, lambda or null for automatic application.
 * @tparam T Selected asset class.
 */
template <class Callback, class T>
concept CContentSlotCallback =
    std::same_as<Callback, std::nullptr_t> ||
    ((std::invocable<Callback&> != std::invocable<Callback&, TContentSlot<T>>) &&
     !std::invocable<Callback&, TContentSlot<T>, TContentSlot<T>> &&
     (Convenience::CSlotSignature<Callback> || Convenience::CSlotSignature<Callback, TContentSlot<T>> ||
      Convenience::CSlotSignature<Callback, const TContentSlot<T>&>));

/** @brief Binds a writable adapter and captures its original resource.
 * @tparam T Asset class inferred from the adapter.
 * @tparam Callback Optional nullary or slot-taking function.
 * @param Target Typed accessors returned by a content adapter.
 * @param Id Public slot key such as Body/Hero.
 * @param OnChanged Deferred game-thread handler. Omit to apply directly.
 * @return Shared handle, empty if registration failed.
 * @pre Keep callback captures valid through RemoveBind.
 */
template <class T, class Callback = std::nullptr_t>
    requires CContentSlotCallback<Callback, T>
[[nodiscard]] TContentSlot<T> BindContentSlot(TContentTarget<T> Target, FName Id, Callback OnChanged = nullptr)
{
	Convenience::FSlotUpdate Update;
	if constexpr (!std::same_as<Callback, std::nullptr_t>)
	{
		if constexpr (std::is_pointer_v<Callback>)
		{
			if (!OnChanged)
			{
				return BindContentSlot(MoveTemp(Target), Id);
			}
		}
		Update = [Fn = MoveTemp(OnChanged)](Convenience::FSlotHandle Handle) mutable
		{
			if constexpr (std::invocable<Callback&>)
			{
				std::invoke(Fn);
			}
			else
			{
				std::invoke(Fn, TContentSlot<T>(MoveTemp(Handle)));
			}
		};
	}
	return TContentSlot<T>(Convenience::RegisterSlot(MoveTemp(Target.Access), Target.AssetClass, Id, MoveTemp(Update)));
}

namespace Convenience
{
/** @brief Borrows the location of an asset pointer, even if it is null.
 * @tparam T Asset type.
 * @tparam Pointer Raw pointer or TObjectPtr.
 * @param Value Storage guaranteed stable by the caller.
 * @return A direct assignment adapter.
 */
template <class T, class Pointer> TContentTarget<T> VariableTarget(Pointer& Value)
{
	FSlotTarget Target;
	Target.Address = std::addressof(Value);
	Target.Read = [&Value]() -> UObject* { return Value; };
	Target.Write = [&Value](UObject* Asset)
	{
		Value = Cast<T>(Asset);
		return true;
	};
	return {MoveTemp(Target)};
}
} // namespace Convenience

/** @brief Binds a native pointer by reference in the current play World.
 * @tparam T Asset type.
 * @tparam Callback Optional change handler.
 * @param Target Writable asset pointer.
 * @param Id Public content key.
 * @param OnChanged Deferred update, or null for automatic writes.
 * @pre Call RemoveBind before moving or destroying the variable.
 * @return Shared handle, empty when no play World can be determined.
 */
template <class T, class Callback = std::nullptr_t>
    requires CContentSlotCallback<Callback, T>
[[nodiscard]] TContentSlot<T> BindContentSlot(T*& Target, FName Id, Callback OnChanged = nullptr)
{
	return BindContentSlot(Convenience::VariableTarget<T>(Target), Id, MoveTemp(OnChanged));
}

/** @brief Binds a reflected asset pointer by reference.
 * @tparam T Asset type.
 * @tparam Callback Optional change handler.
 * @param Target Writable asset pointer.
 * @param Id Public content key.
 * @param OnChanged Deferred update, or null for automatic writes.
 * @pre Call RemoveBind before moving or destroying the variable.
 * @return Shared handle, empty when no play World can be determined.
 */
template <class T, class Callback = std::nullptr_t>
    requires CContentSlotCallback<Callback, T>
[[nodiscard]] TContentSlot<T> BindContentSlot(TObjectPtr<T>& Target, FName Id, Callback OnChanged = nullptr)
{
	return BindContentSlot(Convenience::VariableTarget<T>(Target), Id, MoveTemp(OnChanged));
}
} // namespace Mod
