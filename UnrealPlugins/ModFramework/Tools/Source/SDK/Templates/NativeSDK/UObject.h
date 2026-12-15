// Copyright (c) 2026 Nelaric Contributors
/** @file UObject.h
 * @brief Declares the native SDK representation of Unreal objects.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "ModWasmABI.h"

#include <bit>
#include <span>
#include <vector>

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

/// Author-facing Hook stages and options keep their published numeric values.
enum : uint32
{
	UMF_ExtensionPre = 0,
	UMF_ExtensionPost = 1,
	UMF_ExtensionEvent = 2,
	UMF_ExtensionOn = 3,
	UMF_ExtensionObserve = 0,
	UMF_ExtensionModifyInput = 1,
	UMF_ExtensionCancel = 2,
	UMF_ExtensionModifyResult = 4,
	UMF_ExtensionWrap = 8,
	UMF_ExtensionReplace = 16
};

/// Guest-local values and calls. All addresses below are wasm32 offsets.
namespace Mod::Native
{
struct FExtensionChannels;
template <class> class TGameObject;
struct FWorld;
using FBytes = std::vector<uint8>;

/// Invalid guest state terminates this store. No exception crosses the ABI.
[[noreturn]] inline void Fail()
{
	__builtin_trap();
}

/** @brief Appends a fixed-width numeric projection, never an enclosing C++
 * object.
 * @tparam T Arithmetic type that determines the field width.
 * @param Bytes Output buffer for the projected scalar.
 * @param Value Value to encode using the SDK wire representation.
 */
template <class T> void Put(FBytes& Bytes, T Value)
{
	static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 8 && std::endian::native == std::endian::little);
	if (Bytes.size() > Wire::MaxBytes - sizeof(T))
	{
		Fail();
	}
	const auto Bits = std::bit_cast<std::array<uint8, sizeof(T)>>(Value);
	Bytes.insert(Bytes.end(), Bits.begin(), Bits.end());
}

/** @brief Copies one bounded UTF-8 string. Text has no trailing NUL on the
 * wire.
 * @param Bytes Destination for the length prefix and UTF-8 bytes.
 * @param Text Borrowed string to copy into the request.
 */
inline void PutText(FBytes& Bytes, FStringView Text)
{
	if (Text.size() > 4096 || Text.find('\0') != FStringView::npos)
	{
		Fail();
	}
	Put(Bytes, static_cast<uint32>(Text.size()));
	if (Text.size() > Wire::MaxBytes - Bytes.size())
	{
		Fail();
	}
	Bytes.insert(Bytes.end(), Text.begin(), Text.end());
}

/** @brief Consumes exactly one scalar, rejecting short fields and
 * noncanonical bools.
 * @tparam T Expected arithmetic type of the next field.
 * @param Bytes Input span advanced past the decoded value.
 * @return The decoded scalar.
 */
template <class T> T Take(std::span<const uint8>& Bytes)
{
	static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 8);
	if (Bytes.size() < sizeof(T) || (std::is_same_v<T, bool> && Bytes.front() > 1))
	{
		Fail();
	}
	std::array<uint8, sizeof(T)> Bits{};
	std::memcpy(Bits.data(), Bytes.data(), sizeof(T));
	Bytes = Bytes.subspan(sizeof(T));
	return std::bit_cast<T>(Bits);
}

/** @brief Struct and multi-argument projections specialize this per
 * generated type.
 * @tparam T Declared wire type encoded and decoded by this specialization.
 */
template <class T> struct TCodec
{
	/** @brief Appends the declared scalar.
	 * @param Out Buffer receiving the next field.
	 * @param Value Scalar to encode with the selected codec.
	 */
	static void Encode(FBytes& Out, T Value)
	{
		Put(Out, Value);
	}
	/** @brief Consumes one field from the caller's borrowed payload.
	 * @param Input Remaining bytes, advanced by the encoded field width.
	 * @return The next value of the codec's declared type.
	 */
	static T Decode(std::span<const uint8>& Input)
	{
		return Take<T>(Input);
	}
};

/** @brief Only the opaque object token travels to the host. Session is local
 * to the guest.
 */
struct FGameHandle
{
	uint64 Context = 0;
	uint64 Object = 0;
	explicit operator bool() const
	{
		return Context && Object;
	}
};

/** @brief Identifies the active guest object registry. Never interpreted as
 * authority.
 */
struct FWorldBinding
{
	uint64 Session = 0;
};

/// Installs a receiver only for the synchronous, host-authorized call.
struct FCallFrame
{
	FCallFrame(const UObject& Object, FWorldBinding Binding, std::span<const uint8> Payload, uint32 Allowed)
	    : Receiver(&Object), World(Binding), Input(Payload), Operations(Allowed), Parent(Current)
	{
		Current = this;
	}
	~FCallFrame()
	{
		Current = Parent;
	}
	FCallFrame(const FCallFrame&) = delete;
	FCallFrame& operator=(const FCallFrame&) = delete;

	/** @brief Nested dispatch cannot borrow a suspended receiver's privileges.
	 * @param Object Receiver requesting access to the current callback.
	 * @return The active frame, or null when another receiver owns it.
	 */
	static FCallFrame* Find(const UObject& Object)
	{
		return Current && Current->Receiver == &Object ? Current : nullptr;
	}

	/// Consume the continuation before entering the host, including on failure.
	void Next()
	{
		if (Current != this || bUsedNext || Operations != UMF_ExtensionWrap)
		{
			Fail();
		}
		bUsedNext = true;
		Output.resize(Input.size());
		const int32 Size = Wire::Next(Input.data(), Input.size(), Output.data(), Output.size());
		if (Size < 0 || static_cast<size_t>(Size) != Output.size())
		{
			Fail();
		}
		Action = Wire::Write;
	}

	const UObject* Receiver;
	FWorldBinding World;
	std::span<const uint8> Input;
	uint32 Operations;
	FCallFrame* Parent;
	FBytes Output;
	uint8 Action = Wire::Continue;
	bool bUsedNext = false;
	static inline FCallFrame* Current = nullptr;
};

/** @brief Fails outside a dispatch, including during static initialization
 * and teardown.
 * @return The World binding of the current callback frame.
 */
inline FWorldBinding CurrentWorld()
{
	if (const auto* Frame = FCallFrame::Current)
	{
		return Frame->World;
	}
	Fail();
}

/** @brief Invokes one generated slot. The host independently checks the
 * operation, object and scope. No target address or resolution function is
 * supplied.
 * @tparam T Expected scalar reply type, or void for an empty response.
 * @param Slot Generated index of the published host operation.
 * @param Input Encoded target and arguments borrowed for this request.
 * @return The decoded reply for operations with a return value.
 */
template <class T = void> T Request(uint32 Slot, const FBytes& Input)
{
	CurrentWorld();
	std::array<uint8, 8> Reply{};
	const int32 Size = Wire::Invoke(Slot, Input.data(), Input.size(), Reply.data(), Reply.size());
	if constexpr (std::is_void_v<T>)
	{
		if (Size != 0)
		{
			Fail();
		}
	}
	else
	{
		static_assert(sizeof(T) <= 8);
		if (Size != sizeof(T))
		{
			Fail();
		}
		std::span<const uint8> Bytes(Reply.data(), sizeof(T));
		return Take<T>(Bytes);
	}
}

/** @brief Resolves only an alias allowed by the current game policy.
 * @param Operation Host slot for the permitted alias lookup.
 * @param Alias Game-published alias to resolve.
 * @param Type SDK type required for the returned handle.
 * @return The resolved object token paired with the current session.
 */
inline FGameHandle Resolve(uint32 Operation, FStringView Alias, FStringView Type)
{
	FBytes Bytes;
	PutText(Bytes, Alias);
	PutText(Bytes, Type);
	return {CurrentWorld().Session, Request<uint64>(Operation, Bytes)};
}

/** @brief Issues a bounded log message during an active dispatch only.
 * @param Message Text to send to the host's logging operation.
 */
inline void Log(FStringView Message)
{
	FBytes Bytes;
	PutText(Bytes, Message);
	Request(Wire::Log, Bytes);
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
			::Mod::Native::Fail();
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
		const auto World = Mod::Native::CurrentWorld();
		if (GameView && GameView.Context == World.Session)
		{
			return GameView;
		}
		if (Mod::Native::FCallFrame::Find(*this))
		{
			// Zero selects the source fixed by the host for this frame.
			return {World.Session, 0};
		}
		Mod::Native::Fail();
	}

	/// Continues an On hook once. The host also enforces single use.
	void Next()
	{
		auto* Frame = Mod::Native::FCallFrame::Find(*this);
		if (!Frame)
		{
			Mod::Native::Fail();
		}
		Frame->Next();
	}

	/** @brief Decodes a projected value, rejecting layout or length mismatches.
	 * @tparam T Declared type of the complete hook input.
	 * @return The value decoded from the active frame.
	 */
	template <class T> T ReadHookValue() const
	{
		const auto* Frame = Mod::Native::FCallFrame::Find(*this);
		if (!Frame)
		{
			Mod::Native::Fail();
		}
		auto Bytes = Frame->Input;
		T Result = Mod::Native::TCodec<T>::Decode(Bytes);
		if (!Bytes.empty())
		{
			Mod::Native::Fail();
		}
		return Result;
	}

	/** @brief Stages a field-wise encoded replacement until dispatch completes.
	 * @tparam T Projected type required by the hook signature.
	 * @param Value Replacement data to encode into the current frame.
	 * @param bCancel Select cancellation instead of a value replacement.
	 */
	template <class T> void WriteHookValue(const T& Value, bool bCancel = false)
	{
		auto* Frame = Mod::Native::FCallFrame::Find(*this);
		const uint32 Mask =
		    bCancel ? UMF_ExtensionCancel : UMF_ExtensionModifyInput | UMF_ExtensionModifyResult | UMF_ExtensionReplace;
		if (!Frame || !(Frame->Operations & Mask))
		{
			Mod::Native::Fail();
		}
		Frame->Output.clear();
		Mod::Native::TCodec<T>::Encode(Frame->Output, Value);
		if (Frame->Output.size() != Frame->Input.size())
		{
			Mod::Native::Fail();
		}
		Frame->Action = bCancel ? Mod::Native::Wire::Stop : Mod::Native::Wire::Write;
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
	 * @details Traps if the view is empty.
	 * @details The proxy lives as long as at least one view copy owns it.
	 * @return Computed result for operator.
	 */
	T* operator->() const
	{
		if (!View)
		{
			::Mod::Native::Fail();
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
		if (!View || !Frame || Frame->World.Session != GetHandle().Context)
		{
			return false;
		}
		FBytes Input;
		Put(Input, GetHandle().Object);
		return Request<bool>(Wire::ValidateReference, Input);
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
			FBytes Input;
			Put(Input, Object.Object);
			Request(Wire::RetainReference, Input);
		}
		/// Releases resources owned by the lease.
		~FLease()
		{
			// Closing an instance revokes any leases left outside a call.
			if (FCallFrame::Current && CurrentWorld().Session == World.Session)
			{
				FBytes Input;
				Put(Input, Object.Object);
				Request(Wire::ReleaseReference, Input);
			}
		}

		/// World whose extension or API state is being accessed.
		FWorldBinding World;
		/// Records the object selected for the lease.
		FGameHandle Object;
	};

public:
	/** @brief Takes a view and requests a strong lease from the active World.
	 * @details Traps if the handle or the active scope is refused.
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
	return TGameObject<T>(Resolve(Wire::FindObject, Alias, T::GameTypeId));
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
		Resolve(Wire::LoadClass, Alias, T::GameTypeId);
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
			::Mod::Native::Fail();
		}
		return TGameObject<T>(Resolve(Wire::CreateObject, Alias, T::GameTypeId));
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
