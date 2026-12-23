// Copyright (c) 2026 Nelaric Contributors
/** @file ModService.h
 * @brief v1 service values and continuations. No guest address outlives
 * the active import.
 */
#pragma once

#include "ModArchive.h"
#include <functional>
#include <map>
#include <tuple>

namespace Mod::Native
{
/// Ordered identically to the host service command discriminants.
enum class EServiceCommand : uint32
{
	Invoke,
	Complete,
	Fail,
	Cancel,
	Result,
	Failure,
	Withdraw,
	Acquire
};

/** @brief Opaque synchronous borrow. The host checks its context and type
 * on every use.
 */
struct FServiceObject
{
	uint64 Token = 0;

	FServiceObject() = default;
	FServiceObject(uint64 Value) : Token(Value)
	{
	}
	template <class T>
	    requires requires(const T& Value) { Value.GetHandle(); }
	FServiceObject(const T& Value) : Token(Value.GetHandle().Object)
	{
		if (Value.GetHandle().Context != CurrentWorld().Session)
		{
			Fail();
		}
	}

	/** @brief The host validates the borrowed token and target type on every
	 * operation.
	 * @tparam T Published game view type for the borrowed handle.
	 * @return A view usable only within the synchronous call.
	 */
	template <class T> TGameObject<T> As() const
	{
		return TGameObject<T>({CurrentWorld().Session, Token});
	}
};

/** @brief The host checks the canonical lifetime, type and permission at
 * every invocation.
 */
struct FServiceMethod
{
	FStringView Service;
	FStringView Method;
	FStringView Signature;
	void (*Invoke)(UObject&, Archive::FReader&, uint64, FBytes&);
};

/** @brief One async result belongs to the requesting receiver until
 * completion or destruction.
 */
struct FServiceContinuation
{
	FString Service;
	FString Method;
	FString Signature;
	std::function<void(bool, Archive::FReader&)> Receive;
};

/// Each receiver has a separate set of opaque task IDs.
using FServiceContinuations = std::map<uint64, FServiceContinuation>;

/** @brief Each projection consumes exactly its own fields. Generated record
 * codecs specialize this template.
 * @tparam T Value type represented by this projection.
 */
template <typename T> struct TServiceCodec
{
	static void Write(FBytes& Out, const T& Value)
	{
		if constexpr (std::is_same_v<T, FString>)
		{
			PutText(Out, Value);
		}
		else if constexpr (std::is_enum_v<T>)
		{
			Put(Out, int64(Value));
		}
		else
		{
			Put(Out, Value);
		}
	}

	static T Read(Archive::FReader& Reader)
	{
		if constexpr (std::is_same_v<T, FString>)
		{
			return FString(Reader.String());
		}
		else if constexpr (std::is_enum_v<T>)
		{
			return T(Reader.Number<int64>());
		}
		else
		{
			return Reader.Number<T>();
		}
	}
};

/// Borrowed service values are opaque in the generic projection.
template <> struct TServiceCodec<FServiceObject>
{
	static void Write(FBytes& Out, FServiceObject Value)
	{
		Put(Out, Value.Token);
	}

	static FServiceObject Read(Archive::FReader& Reader)
	{
		return {Reader.Number<uint64>()};
	}
};

/** @brief Object borrows can only be used in the current host-issued frame.
 * @tparam T Published game view type for the borrowed handle.
 */
template <class T> struct TServiceCodec<TGameObject<T>>
{
	static void Write(FBytes& Out, const TGameObject<T>& Value)
	{
		const auto Handle = Value.GetHandle();
		if (Handle.Context != CurrentWorld().Session)
		{
			Fail();
		}
		Put(Out, Handle.Object);
	}

	static TGameObject<T> Read(Archive::FReader& Reader)
	{
		return TGameObject<T>({CurrentWorld().Session, Reader.Number<uint64>()});
	}
};

/** @brief A failed or cancelled operation never supplies a partial result.
 * @tparam T Value type represented by this projection.
 */
template <class T> struct TServiceResult
{
	bool bSucceeded = false;
	T Value{};
};

/// Void methods report only their execution status.
template <> struct TServiceResult<void>
{
	bool bSucceeded = false;
};

namespace Service
{
/** @brief Access requests for the active receiver.
 * @return Pending requests owned by the current receiver.
 */
FServiceContinuations& Continuations();

inline FBytes Header(EServiceCommand Command, uint64 Identity, FStringView ServiceName, FStringView Method,
                     FStringView Signature)
{
	FBytes Input;
	Put(Input, static_cast<uint32>(Command));
	Put(Input, Identity);
	PutText(Input, ServiceName);
	PutText(Input, Method);
	PutText(Input, Signature);
	return Input;
}

inline bool Send(const FBytes& Input, FBytes& Output, uint32 Capacity)
{
	CurrentWorld();
	Output.resize(Capacity);
	const int32 Size = Wire::Invoke(Wire::ServiceCall, Input.data(), Input.size(), Output.data(), Capacity);
	if (Size < 0 || uint32(Size) > Capacity)
	{
		Output.clear();
		return false;
	}
	Output.resize(uint32(Size));
	return true;
}

inline bool Submit(EServiceCommand Command, uint64 Ticket, const FBytes& Payload)
{
	auto Input = Header(Command, Ticket, "Service", "", "umf.sdk.v1");
	Archive::Append(Input, Payload);
	FBytes Output;
	return Send(Input, Output, 0);
}

template <class T> TServiceResult<T> Decode(bool bSucceeded, Archive::FReader& Reader)
{
	TServiceResult<T> Result;
	Result.bSucceeded = bSucceeded;
	if constexpr (!std::is_void_v<T>)
	{
		if (bSucceeded)
		{
			Result.Value = TServiceCodec<T>::Read(Reader);
		}
	}
	if (!Reader.Empty())
	{
		Fail();
	}
	return Result;
}

/** @brief Pin a registration identity without retaining the provider.
 * @param Name Service name in the declared dependency.
 * @param Signature Hash of the complete published interface.
 * @return A live registration ID, or zero when lookup failed.
 */
inline uint64 Resolve(FStringView Name, FStringView Signature)
{
	auto Input = Header(EServiceCommand::Acquire, 0, Name, {}, Signature);
	FBytes Output;
	if (!Send(Input, Output, sizeof(uint64)) || Output.size() != sizeof(uint64))
	{
		return 0;
	}
	return Archive::FReader(Output).Number<uint64>();
}

/** @brief Called by a generated typed wrapper, only from a live callback.
 * @tparam A Input types in their published order.
 * @tparam R Declared method result, including void.
 * @param Binding Retained identity, or zero for direct name lookup.
 * @param Arguments Arguments in declared parameter order.
 * @param Method Name of the published service method.
 * @param Name Published service name.
 * @param Signature Exact method signature from the public contract.
 * @return The typed response or an explicit failure.
 */
template <class R, class... A>
TServiceResult<R> Call(uint64 Binding, FStringView Name, FStringView Method, FStringView Signature,
                       const A&... Arguments)
{
	auto Input = Header(EServiceCommand::Invoke, Binding, Name, Method, Signature);
	(TServiceCodec<A>::Write(Input, Arguments), ...);
	FBytes Output;
	const bool bSucceeded = Send(Input, Output, Wire::MaxBytes);
	Archive::FReader Reader(Output);
	return Decode<R>(bSucceeded, Reader);
}

/** @brief Submit an asynchronous call from the current receiver.
 * @tparam A Input types in their published order.
 * @tparam R Declared method result, including void.
 * @param Binding Retained identity, or zero for direct name lookup.
 * @param Arguments Arguments in declared parameter order.
 * @param Callback Invoked once in a live receiver on terminal delivery.
 * @param Method Name of the published service method.
 * @param Name Published service name.
 * @param Signature Exact method signature from the public contract.
 * @return A cancellable ticket, or zero if submission failed.
 */
template <class R, class... A>
uint64 RequestAsync(uint64 Binding, FStringView Name, FStringView Method, FStringView Signature,
                    std::function<void(TServiceResult<R>)> Callback, const A&... Arguments)
{
	auto& Pending = Continuations();
	if (!Callback || Pending.size() >= 4096)
	{
		return 0;
	}
	auto Input = Header(EServiceCommand::Invoke, Binding, Name, Method, Signature);
	(TServiceCodec<A>::Write(Input, Arguments), ...);
	FBytes Output;
	if (!Send(Input, Output, sizeof(uint64)) || Output.size() != sizeof(uint64))
	{
		return 0;
	}
	Archive::FReader Data(Output);
	const uint64 Id = Data.Number<uint64>();
	Pending.emplace(Id, FServiceContinuation{FString(Name), FString(Method), FString(Signature),
	                                         [Receiver = std::move(Callback)](bool bSuccess, Archive::FReader& Reader)
	                                         { Receiver(Decode<R>(bSuccess, Reader)); }});
	return Id;
}

/** @brief A successful cancellation delivers one terminal failure on a
 * subsequent game tick.
 * @param Ticket Session-local request identity.
 * @return True if the request accepted cancellation.
 */
inline bool Cancel(uint64 Ticket)
{
	return Ticket && Continuations().contains(Ticket) && Submit(EServiceCommand::Cancel, Ticket, {});
}

/** @brief Withdraw an automatic implementation owned by this receiver.
 * @param Name Published service name.
 * @return True if the current receiver withdrew its service.
 */
inline bool Withdraw(FStringView Name)
{
	FBytes Output;
	return Send(Header(EServiceCommand::Withdraw, 0, Name, "", "umf.sdk.v1"), Output, 0);
}
} // namespace Service

/** @brief Provider-owned request receipt. Completion is valid only in a
 * callback on the original instance.
 * @tparam T Result type required to complete this request.
 */
template <class T> class TServiceCompletion
{
public:
	explicit TServiceCompletion(uint64 InTicket) : Ticket(InTicket)
	{
	}

	bool Complete(const T& Value) const
	{
		FBytes Output;
		TServiceCodec<T>::Write(Output, Value);
		return Service::Submit(EServiceCommand::Complete, Ticket, Output);
	}

	bool Fail() const
	{
		return Service::Submit(EServiceCommand::Fail, Ticket, {});
	}

private:
	uint64 Ticket;
};

template <> class TServiceCompletion<void>
{
public:
	explicit TServiceCompletion(uint64 InTicket) : Ticket(InTicket)
	{
	}

	bool Complete() const
	{
		return Service::Submit(EServiceCommand::Complete, Ticket, {});
	}

	bool Fail() const
	{
		return Service::Submit(EServiceCommand::Fail, Ticket, {});
	}

private:
	uint64 Ticket;
};

namespace Service
{
template <auto Method, bool Async, std::size_t... I>
void Invoke(UObject& Owner, Archive::FReader& Reader, uint64 Ticket, FBytes& Output, std::index_sequence<I...>)
{
	using Traits = TMethod<decltype(Method)>;
	using Args = typename Traits::Arguments;
	using Result = typename Traits::Result;
	// List initialization guarantees left-to-right consumption of the projected arguments.
	std::tuple<std::tuple_element_t<I, Args>...> Values{TServiceCodec<std::tuple_element_t<I, Args>>::Read(Reader)...};
	if (!Reader.Empty() || (Ticket != 0) != Async)
	{
		Fail();
	}
	auto& Target = static_cast<typename Traits::Owner&>(Owner);
	if constexpr (Async)
	{
		static_assert(std::is_void_v<Result>);
		using Completion = std::tuple_element_t<sizeof...(I), Args>;
		(Target.*Method)(std::get<I>(Values)..., Completion(Ticket));
	}
	else if constexpr (std::is_void_v<Result>)
	{
		(Target.*Method)(std::get<I>(Values)...);
	}
	else
	{
		TServiceCodec<Result>::Write(Output, (Target.*Method)(std::get<I>(Values)...));
	}
}

/** @brief Construct a typed dispatch adapter for one explicitly exported
 * member.
 * @tparam Async Whether the last parameter is a completion handle.
 * @tparam Method Pointer to the implementing instance method.
 * @param Name Local method name on the service interface.
 * @param ServiceName Binding that owns the public method.
 * @param Signature Exact method signature from the public contract.
 * @return The method descriptor and typed dispatch function.
 */
template <auto Method, bool Async> FServiceMethod Bind(FStringView ServiceName, FStringView Name, FStringView Signature)
{
	using Args = typename TMethod<decltype(Method)>::Arguments;
	constexpr auto Count = std::tuple_size_v<Args>;
	static_assert(!Async || Count > 0);
	return {ServiceName, Name, Signature, [](UObject& Owner, Archive::FReader& In, uint64 Ticket, FBytes& Out)
	        { Invoke<Method, Async>(Owner, In, Ticket, Out, std::make_index_sequence<Count - Async>{}); }};
}

inline bool Dispatch(UObject& Owner, std::span<const FServiceMethod> Methods, FServiceContinuations& Pending,
                     std::span<const uint8> Input, FBytes& Output)
{
	Archive::FReader Reader(Input);
	const auto Command = EServiceCommand(Reader.Number<uint32>());
	const uint64 Ticket = Reader.Number<uint64>();
	const auto Name = Reader.String();
	const auto Function = Reader.String();
	const auto Signature = Reader.String();
	if (Command == EServiceCommand::Invoke)
	{
		for (const auto& Method : Methods)
		{
			if (Method.Service == Name && Method.Method == Function && Method.Signature == Signature)
			{
				Method.Invoke(Owner, Reader, Ticket, Output);
				return true;
			}
		}
		return false;
	}
	if (Command != EServiceCommand::Result && Command != EServiceCommand::Failure)
	{
		return false;
	}
	auto Task = Pending.extract(Ticket);
	if (Task.empty() || Task.mapped().Service != Name || Task.mapped().Method != Function ||
	    Task.mapped().Signature != Signature)
	{
		return false;
	}
	Task.mapped().Receive(Command == EServiceCommand::Result, Reader);
	return true;
}
} // namespace Service
} // namespace Mod::Native

/// Synchronous service parameter or result with the published SDK object type.
template <class T> using TModServiceObject = Mod::Native::TGameObject<T>;

/// Async service completion exposed to author source.
template <class T> using TModServiceCompletion = Mod::Native::TServiceCompletion<T>;
