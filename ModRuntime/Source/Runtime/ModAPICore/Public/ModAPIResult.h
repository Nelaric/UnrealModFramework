// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPIResult.h
 * @brief Defines API errors and typed results shared across call paths.
 * @details Part of the ModAPICore module.
 */
#pragma once

#include "CoreMinimal.h"

/// Shared result, binding, and scope contracts for generated Mod APIs.
namespace Mod::API
{
/** @brief Recoverable status for synchronous calls and World dispatch.
 * @note Blueprint-facing bridges expose these enum values as status codes.
 */
enum class EError : uint8
{
	/// The operation succeeded.
	None,
	/// The operation requires the game thread.
	WrongThread,
	/// A scope, caller, registry, or registration has been revoked.
	BindingExpired,
	/// A requested type or provider is not registered.
	NotRegistered,
	/// The compiled SDK does not match the registered calling table.
	SignatureMismatch,
	/// An object is absent or no longer usable for gameplay.
	ObjectUnavailable,
	/// An object or binding belongs to a different scope.
	ScopeMismatch,
	/// The host has not granted a required permission.
	PermissionDenied,
	/// A mutable operation was attempted through a read-only binding.
	ReadOnly,
	/// An input is invalid for the requested operation.
	InvalidArgument,
	/// The extension recursively entered the same operation.
	ReentrantCall,
	/// The extension World has not published its initial plan.
	NotReady,
	/// A set of extension declarations cannot be resolved.
	Conflict,
	/// The bounded World event queue could not accept another delivery.
	QueueFull,
	/// An independent extension rejected or aborted a callback.
	CallbackFailed,
};
} // namespace Mod::API

/** @brief A synchronous API result containing either a value or a stable
 * error.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> class TModResult
{
public:
	/** @brief Constructs a successful result.
	 * @param InValue The returned value.
	 * @return A result owning the value.
	 */
	static TModResult Success(T InValue)
	{
		TModResult Result(Mod::API::EError::None);
		Result.Value.Emplace(MoveTemp(InValue));
		return Result;
	}

	/** @brief Constructs a failed result.
	 * @param InError A non-success error.
	 * @return A result containing no value.
	 */
	static TModResult Failure(Mod::API::EError InError)
	{
		check(InError != Mod::API::EError::None);
		return TModResult(InError);
	}

	/** @brief Reports whether a value is available.
	 * @return True for a successful result.
	 */
	bool IsSuccess() const
	{
		return Error == Mod::API::EError::None;
	}

	/** @brief Returns the operation status.
	 * @return None on success or a stable failure.
	 */
	Mod::API::EError GetError() const
	{
		return Error;
	}

	/** @brief Borrows the value stored in this result.
	 * @pre IsSuccess() returned true.
	 * @return A reference valid until the result is replaced or destroyed.
	 */
	const T& GetValue() const
	{
		check(IsSuccess());
		return Value.GetValue();
	}

	/** @brief Borrows mutable storage for the successful value.
	 * @pre IsSuccess() returned true.
	 * @return A reference valid until the result is replaced or destroyed.
	 */
	T& GetValue()
	{
		check(IsSuccess());
		return Value.GetValue();
	}

private:
	/** @brief Initializes a mod result for the generated API and extension
	 * runtime.
	 * @param InError In error supplied for the current operation.
	 */
	explicit TModResult(Mod::API::EError InError) : Error(InError)
	{
	}
	/// Records the error selected for the mod result.
	Mod::API::EError Error;
	/// Records the value selected for the mod result.
	TOptional<T> Value;
};

/// A successful operation without a value, or a stable failure.
template <> class TModResult<void>
{
public:
	/** @brief Constructs a successful result.
	 * @return A successful status.
	 */
	static TModResult Success()
	{
		return TModResult(Mod::API::EError::None);
	}

	/** @brief Constructs a failed result.
	 * @param InError A non-success error.
	 * @return A failed status.
	 */
	static TModResult Failure(Mod::API::EError InError)
	{
		check(InError != Mod::API::EError::None);
		return TModResult(InError);
	}

	/** @brief Reports success.
	 * @return True if the operation succeeded.
	 */
	bool IsSuccess() const
	{
		return Error == Mod::API::EError::None;
	}

	/** @brief Returns the operation status.
	 * @return None on success or a stable failure.
	 */
	Mod::API::EError GetError() const
	{
		return Error;
	}

private:
	/** @brief Initializes a mod result for the generated API and extension
	 * runtime.
	 * @param InError In error supplied for the current operation.
	 */
	explicit TModResult(Mod::API::EError InError) : Error(InError)
	{
	}
	/// Records the error selected for the mod result.
	Mod::API::EError Error;
};
