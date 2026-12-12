// Copyright (c) 2026 Nelaric Contributors
/** @file UObject.h
 * @brief Declares the native SDK representation of Unreal objects.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "ModExtensionABI.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

/// Type used for int 8 in the native author SDK.
using int8 = std::int8_t;
/// Type used for uint 8 in the native author SDK.
using uint8 = std::uint8_t;
/// Type used for int 16 in the native author SDK.
using int16 = std::int16_t;
/// Type used for uint 16 in the native author SDK.
using uint16 = std::uint16_t;
/// Type used for int 32 in the native author SDK.
using int32 = std::int32_t;
/// Type used for uint 32 in the native author SDK.
using uint32 = std::uint32_t;
/// Type used for int 64 in the native author SDK.
using int64 = std::int64_t;
/// Type used for uint 64 in the native author SDK.
using uint64 = std::uint64_t;
/// Type used for string in the native author SDK.
using FString = std::string;
/// Type used for string view in the native author SDK.
using FStringView = std::string_view;

class UObject;
class UClass;

namespace Mod::Native
{
/// Generated channel bindings with access to native behavior overrides.
struct FExtensionChannels;
template <class> class TGameObject;
struct FWorld;

/// A failure reported inside the native library.
struct FError
{
	/// Records the code selected for the error.
	uint32 Code;
};

/** @brief Raises a local exception for an unsuccessful ABI call.
 * @param Status Status supplied for the current operation.
 */
inline void Check(uint32 Status)
{
	if (Status != 0)
	{
		throw FError{Status};
	}
}

/** @brief Borrows length-delimited UTF-8 for a synchronous host call.
 * @pre Keep Value's storage alive until the host call returns.
 * @throws FError if the length cannot be represented by the ABI.
 * @param Value Text supplied to the native author SDK.
 * @return UMF native string result for text.
 */
inline UMF_NativeString Text(FStringView Value)
{
	if (Value.size() > std::numeric_limits<uint32>::max())
	{
		throw FError{UMF_ExtensionInvalid};
	}
	return {Value.empty() ? "" : Value.data(), static_cast<uint32>(Value.size())};
}

/// An opaque game view issued to one caller context.
struct FGameHandle
{
	/// Records the context selected for the game handle.
	uint64 Context = 0;
	/// Records the object selected for the game handle.
	uint64 Object = 0;
	/// Reports whether the game handle can be used.
	explicit operator bool() const
	{
		return Context && Object;
	}
	/** @brief Handles to ABI for the game handle.
	 * @return UMF native object handle result for to ABI.
	 */
	UMF_NativeObjectHandle ToABI() const
	{
		return {Context, Object};
	}
};

/// The host and identity of the active Mod session.
struct FWorldBinding
{
	/// Address of the host accessed through the world binding.
	const UMF_ExtensionHostV0* Host = nullptr;
	/// Session token identifying the caller's current scope.
	uint64 Session = 0;
	const UMF_GameInstanceHostV0* GameInstanceHost = nullptr;
};

/** @brief Binds borrowed ABI arguments to one synchronous invocation.
 * @details Frames are stacked per thread so re-entering the host can
 * restore the original receiver and World when the inner frame exits.
 */
struct FCallFrame
{
	/** @brief Initializes a call frame for the native author SDK.
	 * @param InReceiver In receiver supplied for the current operation.
	 * @param InWorld In world supplied for the current operation.
	 * @param InCall In call supplied for the current operation.
	 * @param InReply In reply supplied for the current operation.
	 * @param InOperations In operations supplied for the current operation.
	 */
	FCallFrame(const UObject& InReceiver, FWorldBinding InWorld, const UMF_ExtensionCallV0* InCall = nullptr,
	           UMF_ExtensionReplyV0* InReply = nullptr, uint32 InOperations = UMF_ExtensionObserve)
	    : Receiver(&InReceiver), World(InWorld), Call(InCall), Reply(InReply), Operations(InOperations), Parent(Current)
	{
		Current = this;
	}

	/// Releases resources owned by the call frame.
	~FCallFrame()
	{
		Current = Parent;
	}
	/// Initializes a call frame for the native author SDK.
	FCallFrame(const FCallFrame&) = delete;
	/** @brief Assigns the state of another call frame.
	 * @return Reference to the operator.
	 */
	FCallFrame& operator=(const FCallFrame&) = delete;

	/** @brief Looks up the object used by the call frame.
	 * @param Object Object supplied for the current operation.
	 * @return The find, or nullptr if unavailable.
	 */
	static FCallFrame* Find(const UObject& Object)
	{
		for (auto* Frame = Current; Frame; Frame = Frame->Parent)
		{
			if (Frame->Receiver == &Object)
			{
				return Frame;
			}
		}
		return nullptr;
	}

	/// Handles next for the call frame.
	void Next()
	{
		if (!Call || !Reply || !Call->Next || Operations != UMF_ExtensionWrap || Current != this)
		{
			throw FError{UMF_ExtensionExpired};
		}
		Failure = World.Host->Next(Call->Next, Call->Value, Call->ValueSize, Reply->Value, &Reply->Committed);
		Reply->Action = UMF_ExtensionWrite;
		Check(Failure);
	}

	/// Address of the receiver accessed through the call frame.
	const UObject* Receiver;
	/// World whose extension or API state is being accessed.
	FWorldBinding World;
	/// Address of the call accessed through the call frame.
	const UMF_ExtensionCallV0* Call;
	/// Address of the reply accessed through the call frame.
	UMF_ExtensionReplyV0* Reply;
	/// Records the operations selected for the call frame.
	uint32 Operations;
	/// Records the failure selected for the call frame.
	uint32 Failure = 0;
	/// Address of the parent accessed through the call frame.
	FCallFrame* Parent;
	/// Current position in the work tracked by the call frame.
	static inline thread_local FCallFrame* Current = nullptr;
};

/** @brief Gets the current synchronous callback's borrowed World binding.
 * @throws FError with UMF_ExtensionNotReady outside a call frame.
 * @return World binding result for current world.
 */
inline FWorldBinding CurrentWorld()
{
	if (const auto* Frame = FCallFrame::Current; Frame && Frame->World.Host)
	{
		return Frame->World;
	}
	throw FError{UMF_ExtensionNotReady};
}

/** @brief Gets the checked path used by a generated object argument adapter.
 * @param Handle Handle supplied for the current operation.
 * @param bWritable Whether to apply the writable behavior.
 * @return Text result for object path.
 */
inline FString ObjectPath(FGameHandle Handle, bool bWritable)
{
	if (!Handle)
	{
		return {};
	}
	const auto World = CurrentWorld();
	std::array<char, 4096> Bytes{};
	uint32 Size = 0;
	Check(World.Host->ObjectPath(World.Session, Handle.ToABI(), bWritable, Bytes.data(),
	                             static_cast<uint32>(Bytes.size()), &Size));
	return FString(Bytes.data(), Size);
}

/** @brief Logs through the active session's call frame.
 * @param Message UTF-8 message to log.
 * @details The message is ignored when no call frame is active.
 */
inline void Log(FStringView Message)
{
	if (const auto* Frame = FCallFrame::Current)
	{
		const auto& Binding = Frame->World;
		Check(Binding.Host ? Binding.Host->Log(Binding.Session, Text(Message))
		                   : Binding.GameInstanceHost->Log(Binding.Session, Text(Message)));
	}
}

/** @brief Formats a native Mod log message.
 * @param Format Format supplied for the current operation.
 * @param Args Args supplied for the current operation.
 * @tparam TArgs Args type or value selected by the caller.
 */
template <class... TArgs> void Log(const char* Format, TArgs&&... Args)
{
	if constexpr (sizeof...(Args) == 0)
	{
		Log(FStringView(Format));
	}
	else
	{
		std::array<char, 4097> Buffer{};
		const int Count = std::snprintf(Buffer.data(), Buffer.size(), Format, std::forward<TArgs>(Args)...);
		if (Count < 0 || static_cast<std::size_t>(Count) >= Buffer.size())
		{
			throw FError{UMF_ExtensionInvalid};
		}
		Log(FStringView(Buffer.data(), static_cast<std::size_t>(Count)));
	}
}
} // namespace Mod::Native

/// An independent native Mod object or an SDK behavior proxy.
class UObject
{
public:
	/** @brief Returns the reflected type of this receiver.
	 * @return Reference to the class.
	 */
	virtual const UClass& GetClass() const;
	/** @brief Returns the public descriptor for the SDK object root.
	 * @return Reference to the static class.
	 */
	static const UClass& StaticClass();
	/** @brief Returns this object's World-local Mod identity.
	 * @return Object ID value produced by the operation.
	 */
	uint64 GetObjectId() const
	{
		return ObjectId;
	}
	/// Releases the object's own native storage.
	virtual ~UObject() = default;

public:
	/// Initializes an object for the native author SDK.
	UObject() = default;
	/// Initializes an object for the native author SDK.
	UObject(const UObject&) = delete;
	/** @brief Assigns the state of another object.
	 * @return Reference to the operator.
	 */
	UObject& operator=(const UObject&) = delete;

protected:
	/** @brief Gets the authorized receiver for a generated game call.
	 * @return Game handle result for game target.
	 */
	Mod::Native::FGameHandle GetGameTarget() const
	{
		if (GameView)
		{
			return GameView;
		}
		if (const auto* Frame = Mod::Native::FCallFrame::Find(*this);
		    Frame && Frame->Call && Frame->Call->ObjectContext && Frame->Call->SourceObject)
		{
			return {Frame->Call->ObjectContext, Frame->Call->SourceObject};
		}
		throw Mod::Native::FError{UMF_ExtensionUnavailable};
	}

	/** @brief Runs the active Wrap continuation with its existing input.
	 * @pre The current call frame belongs to this receiver and allows Wrap.
	 * @throws Mod::Native::FError if the continuation is unavailable or fails.
	 */
	void Next()
	{
		auto* Frame = Mod::Native::FCallFrame::Find(*this);
		if (!Frame)
		{
			throw Mod::Native::FError{UMF_ExtensionExpired};
		}
		Frame->Next();
	}

	/** @brief Copies a callback's payload as its generated wire type.
	 * @pre T is the exact wire type for this stage of the generated channel.
	 * @details This adapter checks the byte count. Type identity is supplied
	 * by the generated entry point.
	 * @tparam T Value type carried or operated on by this template.
	 * @return Computed result for hook value.
	 */
	template <class T> T ReadHookValue() const
	{
		static_assert(std::is_trivially_copyable_v<T>);
		const auto* Frame = Mod::Native::FCallFrame::Find(*this);
		if (!Frame || !Frame->Call || !Frame->Call->Value || Frame->Call->ValueSize != sizeof(T))
		{
			throw Mod::Native::FError{UMF_ExtensionInvalid};
		}
		T Value{};
		std::memcpy(&Value, Frame->Call->Value, sizeof(T));
		return Value;
	}

	/** @brief Offers a complete replacement or cancellation value.
	 * @param Value Input supplied for the native author SDK.
	 * @param bCancel Whether to apply the cancel behavior.
	 * @tparam T Value type carried or operated on by this template.
	 */
	template <class T> void WriteHookValue(const T& Value, bool bCancel = false)
	{
		static_assert(std::is_trivially_copyable_v<T>);
		auto* Frame = Mod::Native::FCallFrame::Find(*this);
		if (!Frame || !Frame->Reply || !Frame->Reply->Value || Frame->Reply->ValueSize != sizeof(T))
		{
			throw Mod::Native::FError{UMF_ExtensionInvalid};
		}
		const auto Operation = bCancel ? UMF_ExtensionCancel
		                               : (UMF_ExtensionModifyInput | UMF_ExtensionModifyResult | UMF_ExtensionReplace);
		if ((Frame->Operations & Operation) == 0)
		{
			throw Mod::Native::FError{UMF_ExtensionDenied};
		}
		std::memcpy(Frame->Reply->Value, &Value, sizeof(T));
		Frame->Reply->Action = bCancel ? UMF_ExtensionStop : UMF_ExtensionWrite;
	}

private:
	friend struct Mod::Native::FWorld;
	template <class> friend class Mod::Native::TGameObject;
	/// Object identity in the native World's object registry.
	uint64 ObjectId = 0;
	/// Host-issued handle when this object represents a game view.
	Mod::Native::FGameHandle GameView;
};

namespace Mod::Native
{
/** @brief A copyable proxy for an authorized game object.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> class TGameObject
{
public:
	/// Represents a null view until given a host handle.
	TGameObject() = default;
	/** @brief Wraps a handle returned by a generated SDK call.
	 * @param Handle Handle supplied for the current operation.
	 */
	explicit TGameObject(FGameHandle Handle)
	{
		if (Handle)
		{
			View = std::make_shared<T>();
			View->GameView = Handle;
		}
	}
	/** @brief Borrows the proxy used for generated game calls.
	 * @throws FError if the view is empty.
	 * @details The proxy lives as long as at least one view copy owns it.
	 * @return Computed result for operator.
	 */
	T* operator->() const
	{
		if (!View)
		{
			throw FError{UMF_ExtensionUnavailable};
		}
		return View.get();
	}
	/** @brief Returns the opaque handle for an authorized SDK operation.
	 * @return Game handle result for handle.
	 */
	FGameHandle GetHandle() const
	{
		return View ? View->GameView : FGameHandle{};
	}
	/// Tests presence of a handle. Use IsValid to check host authorization.
	explicit operator bool() const
	{
		return static_cast<bool>(View);
	}
	/** @brief Validates the handle through the host in the current call frame.
	 * @return True when the valid condition holds.
	 */
	bool IsValid() const
	{
		const auto* Frame = FCallFrame::Current;
		return View && Frame && Frame->World.Host &&
		       Frame->World.Host->Reference(Frame->World.Session, UMF_NativeValidateReference, GetHandle().ToABI()) ==
		           UMF_ExtensionOk;
	}

private:
	/// Shared view state used by the game object.
	std::shared_ptr<T> View;
};

/** @brief Shares a host-approved strong game object lease across copies.
 * @details The last copy attempts to release it. Drop leases on the Game
 * Thread before World teardown so the host can process the release.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> class TStrongGameObject
{
	/// Provides lease support for the native author SDK.
	struct FLease
	{
		/** @brief Initializes a lease for the native author SDK.
		 * @param Bind Bind supplied for the current operation.
		 * @param Handle Handle supplied for the current operation.
		 */
		FLease(FWorldBinding Bind, FGameHandle Handle) : World(Bind), Object(Handle)
		{
			Check(World.Host->Reference(World.Session, UMF_NativeRetainReference, Object.ToABI()));
		}
		/// Releases resources owned by the lease.
		~FLease()
		{
			World.Host->Reference(World.Session, UMF_NativeReleaseReference, Object.ToABI());
		}

		/// World whose extension or API state is being accessed.
		FWorldBinding World;
		/// Records the object selected for the lease.
		FGameHandle Object;
	};

public:
	/** @brief Takes a view and requests a strong lease from the active World.
	 * @throws FError if the handle or the active scope is refused.
	 * @param Object Object supplied for the current operation.
	 */
	explicit TStrongGameObject(TGameObject<T> Object)
	    : View(std::move(Object)), Lease(std::make_shared<FLease>(CurrentWorld(), View.GetHandle()))
	{
	}
	/** @brief Borrows the weak view stored in this lease wrapper.
	 * @details The reference expires with this wrapper. A copied value can
	 * outlive it and is subject to host validity checks.
	 * @return Reference to the get.
	 */
	const TGameObject<T>& Get() const
	{
		return View;
	}

private:
	/// Records the view selected for the strong game object.
	TGameObject<T> View;
	/// Shared lease state used by the strong game object.
	std::shared_ptr<FLease> Lease;
};

/** @brief Resolves an explicitly offered game object on the current World.
 * @param Alias Alias supplied for the current operation.
 * @tparam T Value type carried or operated on by this template.
 * @return Game object result for game object.
 */
template <class T> TGameObject<T> FindGameObject(FStringView Alias)
{
	const auto World = CurrentWorld();
	UMF_NativeObjectHandle Out{};
	Check(World.Host->ResolveObject(World.Session, UMF_NativeFindObject, Text(Alias), Text(T::GameTypeId), &Out));
	return TGameObject<T>(FGameHandle{Out.Context, Out.Object});
}

/** @brief An SDK class reference obtained from an approved game alias.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> class TGameClass
{
public:
	/** @brief Loads the class named by a host-authorized alias.
	 * @param InAlias In alias supplied for the current operation.
	 */
	explicit TGameClass(FString InAlias) : Alias(std::move(InAlias)), World(CurrentWorld())
	{
		UMF_NativeObjectHandle Unused{};
		Check(World.Host->ResolveObject(World.Session, UMF_NativeLoadClass, Text(Alias), Text(T::GameTypeId), &Unused));
	}

	/** @brief Gets the public SDK descriptor associated with this class.
	 * @return Reference to the class.
	 */
	const UClass& GetClass() const
	{
		return T::StaticClass();
	}

	/** @brief Requests construction in the same World session that loaded the
	 * alias.
	 * @return Game object result for new object.
	 */
	TGameObject<T> NewObject() const
	{
		if (CurrentWorld().Session != World.Session)
		{
			throw FError{UMF_ExtensionScope};
		}
		UMF_NativeObjectHandle Out{};
		Check(World.Host->ResolveObject(World.Session, UMF_NativeCreateObject, Text(Alias), Text(T::GameTypeId), &Out));
		return TGameObject<T>(FGameHandle{Out.Context, Out.Object});
	}

private:
	/// Records the alias selected for the game class.
	FString Alias;
	/// World whose extension or API state is being accessed.
	FWorldBinding World;
};
} // namespace Mod::Native

/** @brief A strong reference to a Mod-owned object.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> using TStrongObjectPtr = std::shared_ptr<T>;
/** @brief An observing reference to a Mod-owned object.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> using TWeakObjectPtr = std::weak_ptr<T>;

/** @brief Accepts an Unreal-style text literal in a native author source file.
 * @param Value The literal written in the author source.
 */
#define TEXT(Value) Value
/** @brief Forwards author logging arguments to the native SDK logger.
 * @param Category Unreal-style category accepted by the author logging macro.
 * @param Verbosity Unreal-style verbosity accepted by the author logging
 * macro.
 */
#define UE_LOG(Category, Verbosity, ...) ::Mod::Native::Log(__VA_ARGS__)
/// Accepts a class reflection annotation in native author code.
#define UCLASS(...)
/// Accepts a property reflection annotation in native author code.
#define UPROPERTY(...)
/// Accepts a function reflection annotation in native author code.
#define UFUNCTION(...)
/** @brief Forms the generated body macro name for an authored line.
 * @param File Generated token identifying the authored source file.
 * @param Line Source line for which the generated body was emitted.
 */
#define UMF_BODY_NAME_IMPL(File, Line) File##_##Line##_BODY
/** @brief Expands the source identity before forming its body macro name.
 * @param File Generated token identifying the authored source file.
 * @param Line Source line for which the generated body was emitted.
 */
#define UMF_BODY_NAME(File, Line) UMF_BODY_NAME_IMPL(File, Line)
/// Selects the author SDK declaration generated for this source line.
#define GENERATED_BODY() UMF_BODY_NAME(UMF_CURRENT_FILE, __LINE__)
