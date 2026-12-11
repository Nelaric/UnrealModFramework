// Copyright (c) 2026 Nelaric Contributors
/** @file UObject.h */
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

using int8 = std::int8_t;
using uint8 = std::uint8_t;
using int16 = std::int16_t;
using uint16 = std::uint16_t;
using int32 = std::int32_t;
using uint32 = std::uint32_t;
using int64 = std::int64_t;
using uint64 = std::uint64_t;
using FString = std::string;
using FStringView = std::string_view;

class UObject;
class UClass;

namespace Mod::Native
{
template <class> struct TChannel;
template <class> class TGameObject;
struct FWorld;

/// A failure reported inside the native library.
struct FError
{
	uint32 Code;
};

/// Raises a local exception for an unsuccessful ABI call.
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
	uint64 Context = 0;
	uint64 Object = 0;
	explicit operator bool() const
	{
		return Context && Object;
	}
	UMF_NativeObjectHandle ToABI() const
	{
		return {Context, Object};
	}
};

/// The host and identity of the active Mod session.
struct FWorldBinding
{
	const UMF_ExtensionHostV2* Host = nullptr;
	uint64 Session = 0;
	const UMF_GameInstanceHostV1* GameInstanceHost = nullptr;
};

/** @brief Binds borrowed ABI arguments to one synchronous invocation.
 * @details Frames are stacked per thread so re-entering the host can
 * restore the original receiver and World when the inner frame exits.
 */
struct FCallFrame
{
	FCallFrame(const UObject& InReceiver, FWorldBinding InWorld, const UMF_ExtensionCallV2* InCall = nullptr,
	           UMF_ExtensionReplyV1* InReply = nullptr, uint32 InOperations = UMF_ExtensionObserve)
	    : Receiver(&InReceiver), World(InWorld), Call(InCall), Reply(InReply), Operations(InOperations), Parent(Current)
	{
		Current = this;
	}

	~FCallFrame()
	{
		Current = Parent;
	}
	FCallFrame(const FCallFrame&) = delete;
	FCallFrame& operator=(const FCallFrame&) = delete;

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

	const UObject* Receiver;
	FWorldBinding World;
	const UMF_ExtensionCallV2* Call;
	UMF_ExtensionReplyV1* Reply;
	uint32 Operations;
	uint32 Failure = 0;
	FCallFrame* Parent;
	static inline thread_local FCallFrame* Current = nullptr;
};

/** @brief Gets the current synchronous callback's borrowed World binding.
 * @throws FError with UMF_ExtensionNotReady outside a call frame.
 */
inline FWorldBinding CurrentWorld()
{
	if (const auto* Frame = FCallFrame::Current; Frame && Frame->World.Host)
	{
		return Frame->World;
	}
	throw FError{UMF_ExtensionNotReady};
}

/// Gets the checked path used by a generated object argument adapter.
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

/// Formats a native Mod log message.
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
	/// Returns the reflected type of this receiver.
	virtual const UClass& GetClass() const;
	/// Returns the public descriptor for the SDK object root.
	static const UClass& StaticClass();
	/// Returns this object's World-local Mod identity.
	uint64 GetObjectId() const
	{
		return ObjectId;
	}
	/// Releases the object's own native storage.
	virtual ~UObject() = default;

public:
	UObject() = default;
	UObject(const UObject&) = delete;
	UObject& operator=(const UObject&) = delete;

protected:
	/// Gets the authorized receiver for a generated game call.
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

	/// Offers a complete replacement or cancellation value.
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
	uint64 ObjectId = 0;
	Mod::Native::FGameHandle GameView;
};

namespace Mod::Native
{
/// A copyable proxy for an authorized game object.
template <class T> class TGameObject
{
public:
	/// Represents a null view until given a host handle.
	TGameObject() = default;
	/// Wraps a handle returned by a generated SDK call.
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
	 */
	T* operator->() const
	{
		if (!View)
		{
			throw FError{UMF_ExtensionUnavailable};
		}
		return View.get();
	}
	/// Returns the opaque handle for an authorized SDK operation.
	FGameHandle GetHandle() const
	{
		return View ? View->GameView : FGameHandle{};
	}
	/// Tests presence of a handle. Use IsValid to check host authorization.
	explicit operator bool() const
	{
		return static_cast<bool>(View);
	}
	/// Validates the handle through the host in the current call frame.
	bool IsValid() const
	{
		const auto* Frame = FCallFrame::Current;
		return View && Frame && Frame->World.Host &&
		       Frame->World.Host->Reference(Frame->World.Session, UMF_NativeValidateReference, GetHandle().ToABI()) ==
		           UMF_ExtensionOk;
	}

private:
	std::shared_ptr<T> View;
};

/** @brief Shares a host-approved strong game object lease across copies.
 * @details The last copy attempts to release it. Drop leases on the Game
 * Thread before World teardown so the host can process the release.
 */
template <class T> class TStrongGameObject
{
	struct FLease
	{
		FLease(FWorldBinding Bind, FGameHandle Handle) : World(Bind), Object(Handle)
		{
			Check(World.Host->Reference(World.Session, UMF_NativeRetainReference, Object.ToABI()));
		}
		~FLease()
		{
			World.Host->Reference(World.Session, UMF_NativeReleaseReference, Object.ToABI());
		}

		FWorldBinding World;
		FGameHandle Object;
	};

public:
	/** @brief Takes a view and requests a strong lease from the active World.
	 * @throws FError if the handle or the active scope is refused.
	 */
	explicit TStrongGameObject(TGameObject<T> Object)
	    : View(std::move(Object)), Lease(std::make_shared<FLease>(CurrentWorld(), View.GetHandle()))
	{
	}
	/** @brief Borrows the weak view stored in this lease wrapper.
	 * @details The reference expires with this wrapper. A copied value can
	 * outlive it and is subject to host validity checks.
	 */
	const TGameObject<T>& Get() const
	{
		return View;
	}

private:
	TGameObject<T> View;
	std::shared_ptr<FLease> Lease;
};

/// Resolves an explicitly offered game object on the current World.
template <class T> TGameObject<T> FindGameObject(FStringView Alias)
{
	const auto World = CurrentWorld();
	UMF_NativeObjectHandle Out{};
	Check(World.Host->ResolveObject(World.Session, UMF_NativeFindObject, Text(Alias), Text(T::GameTypeId), &Out));
	return TGameObject<T>(FGameHandle{Out.Context, Out.Object});
}

/// An SDK class reference obtained from an approved game alias.
template <class T> class TGameClass
{
public:
	/// Loads the class named by a host-authorized alias.
	explicit TGameClass(FString InAlias) : Alias(std::move(InAlias)), World(CurrentWorld())
	{
		UMF_NativeObjectHandle Unused{};
		Check(World.Host->ResolveObject(World.Session, UMF_NativeLoadClass, Text(Alias), Text(T::GameTypeId), &Unused));
	}

	/// Gets the public SDK descriptor associated with this class.
	const UClass& GetClass() const
	{
		return T::StaticClass();
	}

	/// Requests construction in the same World session that loaded the alias.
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
	FString Alias;
	FWorldBinding World;
};
} // namespace Mod::Native

/// A strong reference to a Mod-owned object.
template <class T> using TStrongObjectPtr = std::shared_ptr<T>;
/// An observing reference to a Mod-owned object.
template <class T> using TWeakObjectPtr = std::weak_ptr<T>;

#define TEXT(Value) Value
#define UE_LOG(Category, Verbosity, ...) ::Mod::Native::Log(__VA_ARGS__)
#define UCLASS(...)
#define UPROPERTY(...)
#define UFUNCTION(...)
#define UMF_BODY_NAME_IMPL(File, Line) File##_##Line##_BODY
#define UMF_BODY_NAME(File, Line) UMF_BODY_NAME_IMPL(File, Line)
#define GENERATED_BODY() UMF_BODY_NAME(UMF_CURRENT_FILE, __LINE__)
