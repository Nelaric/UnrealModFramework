// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPIProjectedCalls.h
 * @brief Type-safe adaptation of generated game calling tables for ModAPI.
 * @details The game retains its immutable table. Only scalar values, bounded
 * strings and opaque object tokens cross the current synchronous frame.
 */
#pragma once

#include "ModAPIObject.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/Object.h"

#include <tuple>
#include <type_traits>
#include <utility>

namespace Mod::API
{
/** @brief Game Thread projection for one already authorized target. All views
 * are borrowed for the call.
 */
struct MODAPICORE_API FProjectedCall
{
	/** @brief Generated methods recheck their exact permissions and mutability on
	 * this binding.
	 */
	const FObjectBinding& Target;
	/** @brief Unconsumed parameters. Full consumption is required before entering
	 * game code.
	 */
	TConstArrayView<uint8> Input;
	/// Caller-owned temporary result, committed only on success.
	TArray<uint8>& Output;
	/** @brief Resolves a token from this receiver only, checking type and
	 * read-only access.
	 */
	TFunctionRef<UObject*(uint64, UClass*, bool)> Resolve;
	/// Issues a token for an already projected return value, or zero on rejection.
	TFunctionRef<uint64(FObjectBinding)> Publish;

	/** @brief Decodes a length-prefixed, null-free UTF-8 string.
	 * @param Bytes Unread arguments. A bad length or payload may consume the
	 * prefix.
	 * @param Out Decoded text on success, empty on failure.
	 * @return False for missing bytes, invalid encoding or more than 4096 bytes
	 * of text.
	 */
	static bool ReadText(TConstArrayView<uint8>& Bytes, FString& Out);

	/** @brief Decodes one scalar without consuming invalid input.
	 * @tparam T Arithmetic type of up to eight bytes.
	 * @param Bytes Unread payload, advanced by the scalar width on success.
	 * @param Out Destination for the decoded scalar. Discard on failure.
	 * @return False for truncation, a noncanonical bool or a nonfinite number.
	 */
	template <class T> static bool ReadNumber(TConstArrayView<uint8>& Bytes, T& Out)
	{
		static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 8);
		if (Bytes.Num() < static_cast<int32>(sizeof(T)))
		{
			return false;
		}
		if constexpr (std::is_same_v<T, bool>)
		{
			if (Bytes[0] > 1)
			{
				return false;
			}
			Out = Bytes[0] != 0;
		}
		else
		{
			FMemory::Memcpy(&Out, Bytes.GetData(), sizeof(T));
			if constexpr (std::is_floating_point_v<T>)
			{
				if (!FMath::IsFinite(Out))
				{
					return false;
				}
			}
		}
		Bytes = Bytes.RightChop(sizeof(T));
		return true;
	}

	/** @brief Appends one scalar return value to the temporary result.
	 * @tparam T Projected scalar type.
	 * @param Value Result to encode, with bool normalized to zero or one.
	 * @return False for unsupported types or nonfinite floating point values.
	 */
	template <class T> bool Write(const T& Value)
	{
		if constexpr (std::is_same_v<T, bool>)
		{
			Output.Add(Value ? 1 : 0);
			return true;
		}
		else if constexpr (std::is_arithmetic_v<T> && sizeof(T) <= 8)
		{
			if constexpr (std::is_floating_point_v<T>)
			{
				if (!FMath::IsFinite(Value))
				{
					return false;
				}
			}
			Output.Append(reinterpret_cast<const uint8*>(&Value), sizeof(T));
			return true;
		}
		else
		{
			return false;
		}
	}

	/** @brief Publishes a revocable binding and writes its token.
	 * @tparam T Source object type of the generated view.
	 * @param View Returned object view whose binding the host must authorize.
	 * @return False if publication fails or its token cannot be encoded.
	 */
	template <class T> bool Write(const FModRuntimeObject<T>& View)
	{
		const uint64 Token = Publish(FViewFactory::GetBinding(View));
		return Token && Write(Token);
	}

	/** @brief Decodes one parameter and resolves any nonzero object token.
	 * @tparam T Declared argument type without references.
	 * @param Out Receives the scalar, string or borrowed object on success.
	 * @failure Discard the partially consumed call and argument.
	 * @return False for invalid data, unsupported types or a token outside this
	 * receiver's authority.
	 */
	template <class T> bool Read(T& Out)
	{
		if constexpr (std::is_arithmetic_v<T>)
		{
			return ReadNumber(Input, Out);
		}
		else if constexpr (std::is_same_v<T, FString>)
		{
			return ReadText(Input, Out);
		}
		else if constexpr (std::is_pointer_v<T> &&
		                   requires { std::remove_cv_t<std::remove_pointer_t<T>>::StaticClass(); })
		{
			uint64 Token = 0;
			if (!ReadNumber(Input, Token))
			{
				return false;
			}
			if (!Token)
			{
				Out = nullptr;
				return true;
			}
			using FObject = std::remove_cv_t<std::remove_pointer_t<T>>;
			Out = static_cast<T>(Resolve(Token, FObject::StaticClass(), !std::is_const_v<std::remove_pointer_t<T>>));
			return Out != nullptr;
		}
		else
		{
			return false;
		}
	}

	/** @brief Calls the typed thunk after decoding the entire argument stream.
	 * @tparam TResult Published result type, including void for no result.
	 * @tparam TArgs Parameter types in the original declaration order.
	 * @param Method Game-owned thunk receiving the authorized target first.
	 * @return None on success, InvalidArgument for a missing method or invalid
	 * input, or the invocation or result projection error.
	 */
	template <class TResult, class... TArgs> EError Run(TModResult<TResult> (*Method)(const FObjectBinding&, TArgs...))
	{
		std::tuple<std::decay_t<TArgs>...> Arguments{};
		if constexpr (sizeof...(TArgs) > 0)
		{
			if (!std::apply([this](auto&... Args) { return (Read(Args) && ...); }, Arguments))
			{
				return EError::InvalidArgument;
			}
		}
		if (!Method || !Input.IsEmpty())
		{
			return EError::InvalidArgument;
		}
		auto Result = std::apply([&](auto&... Args) { return Method(Target, Args...); }, Arguments);
		if (!Result.IsSuccess())
		{
			return Result.GetError();
		}
		if constexpr (!std::is_void_v<TResult>)
		{
			if (!Write(Result.GetValue()))
			{
				return EError::ObjectUnavailable;
			}
		}
		return EError::None;
	}
};

/** @brief Retains the original host table and a checked projection for each
 * typed member in declaration order.
 */
class FPublishedCalls
{
public:
	/// Empty until the generated descriptor installs a table.
	FPublishedCalls() = default;
	/** @brief Preserves an opaque host table without exposing guest methods.
	 * @param Table Borrowed pointer valid for the registration lifetime.
	 */
	FPublishedCalls(const void* Table) : Native(Table)
	{
	}
	/** @brief Binds any number of generated methods in descriptor order.
	 * @tparam TMethods Original thunk pointer types.
	 * @param Table Borrowed native table retained for host views.
	 * @param Entries Ordered fields including any unsupported slots.
	 * @pre The owning game module keeps the table and methods valid until
	 * revocation.
	 * @return A projection with stable indices. Missing methods and count
	 * mismatches reject invocation.
	 */
	template <class... TMethods> static FPublishedCalls FromMethods(const void* Table, TMethods... Entries)
	{
		FPublishedCalls Result(Table);
		(Result.Add(Entries), ...);
		return Result;
	}
	/** @brief Captures typed aggregate fields in the generating module.
	 * @tparam T Native calling table type.
	 * @param Table Borrowed table, valid until revocation. A null pointer or
	 * unsupported layout leaves the guest projection empty.
	 */
	template <class T> FPublishedCalls(const T* Table) : Native(Table)
	{
		if constexpr (std::is_class_v<T> && requires { sizeof(T); })
		{
			if (Table)
			{
				Bind(*Table);
			}
		}
	}
	/// Preserve existing typed host views and their registration lifetime.
	operator const void*() const
	{
		return Native;
	}
	/** @brief Selects a published adapter by its descriptor position.
	 * @param Index Zero-based method slot chosen by the host.
	 * @param Count Number of methods in the registered descriptor.
	 * @param Call Borrowed receiver and input with a temporary output buffer.
	 * @return SignatureMismatch for an incomplete table or absent slot,
	 * otherwise the typed adapter's status.
	 */
	EError Invoke(int32 Index, int32 Count, FProjectedCall& Call) const
	{
		return Methods.Num() == Count && Methods.IsValidIndex(Index) && Methods[Index] ? Methods[Index](Call)
		                                                                               : EError::SignatureMismatch;
	}

private:
	/** @brief Reserves the index of an unsupported table field.
	 * @tparam T Field type without a matching typed call adapter.
	 */
	template <class T> void Add(T)
	{
		Methods.AddDefaulted();
	}
	/** @brief Binds a compiler-resolved method to its typed call adapter.
	 * @tparam TResult Value returned through the generated result wrapper.
	 * @tparam TArgs Declared parameter types following the target binding.
	 * @param Method Borrowed thunk owned by the registering game module.
	 */
	template <class TResult, class... TArgs> void Add(TModResult<TResult> (*Method)(const FObjectBinding&, TArgs...))
	{
		Methods.Add([Method](FProjectedCall& Call) { return Call.Run(Method); });
	}

	/** @brief Probes the arity of a generated aggregate table.
	 * @tparam T Candidate calling table type.
	 * @tparam I Field positions supplying one null initializer each.
	 * @return True if the aggregate accepts this many null initializers.
	 */
	template <class T, size_t... I> static constexpr bool Accepts(std::index_sequence<I...>)
	{
		return requires { T{(static_cast<void>(I), nullptr)...}; };
	}

	/** @brief Adapts a generated aggregate of up to 64 pointer fields.
	 * @tparam T Complete table type known to the generating module.
	 * @param Table Borrowed table to visit in declaration order.
	 * @details Larger tables use FromMethods. Unsupported layouts never enable
	 * a raw guest call.
	 */
	template <class T> void Bind(const T& Table)
	{
		constexpr size_t Count = sizeof(T) / sizeof(void (*)());
		if constexpr (std::is_aggregate_v<T> && Count > 0 && Count <= 64 &&
		              Accepts<T>(std::make_index_sequence<Count>{}) &&
		              !Accepts<T>(std::make_index_sequence<Count + 1>{}))
		{
			const auto AddAll = [this](auto... Functions) { (Add(Functions), ...); };
#define UMF_BIND_TABLE(N, ...)                                                                                         \
	if constexpr (Count == N)                                                                                          \
	{                                                                                                                  \
		const auto& [__VA_ARGS__] = Table;                                                                             \
		AddAll(__VA_ARGS__);                                                                                           \
	}
#define UMF_BIND_GROUP(N, A, B, C, D, E, F, G, H, ...)                                                                 \
	UMF_BIND_TABLE(N + 1, __VA_ARGS__ __VA_OPT__(, ) A)                                                                \
	UMF_BIND_TABLE(N + 2, __VA_ARGS__ __VA_OPT__(, ) A, B)                                                             \
	UMF_BIND_TABLE(N + 3, __VA_ARGS__ __VA_OPT__(, ) A, B, C)                                                          \
	UMF_BIND_TABLE(N + 4, __VA_ARGS__ __VA_OPT__(, ) A, B, C, D)                                                       \
	UMF_BIND_TABLE(N + 5, __VA_ARGS__ __VA_OPT__(, ) A, B, C, D, E)                                                    \
	UMF_BIND_TABLE(N + 6, __VA_ARGS__ __VA_OPT__(, ) A, B, C, D, E, F)                                                 \
	UMF_BIND_TABLE(N + 7, __VA_ARGS__ __VA_OPT__(, ) A, B, C, D, E, F, G)                                              \
	UMF_BIND_TABLE(N + 8, __VA_ARGS__ __VA_OPT__(, ) A, B, C, D, E, F, G, H)
#define UMF_PROJECT_GROUP_0 Method0, Method1, Method2, Method3, Method4, Method5, Method6, Method7
#define UMF_PROJECT_GROUP_1 Method8, Method9, Method10, Method11, Method12, Method13, Method14, Method15
#define UMF_PROJECT_GROUP_2 Method16, Method17, Method18, Method19, Method20, Method21, Method22, Method23
#define UMF_PROJECT_GROUP_3 Method24, Method25, Method26, Method27, Method28, Method29, Method30, Method31
#define UMF_PROJECT_GROUP_4 Method32, Method33, Method34, Method35, Method36, Method37, Method38, Method39
#define UMF_PROJECT_GROUP_5 Method40, Method41, Method42, Method43, Method44, Method45, Method46, Method47
#define UMF_PROJECT_GROUP_6 Method48, Method49, Method50, Method51, Method52, Method53, Method54, Method55
#define UMF_PROJECT_GROUP_7 Method56, Method57, Method58, Method59, Method60, Method61, Method62, Method63
			UMF_BIND_GROUP(0, Method0, Method1, Method2, Method3, Method4, Method5, Method6, Method7)
			UMF_BIND_GROUP(8, Method8, Method9, Method10, Method11, Method12, Method13, Method14, Method15,
			               UMF_PROJECT_GROUP_0)
			UMF_BIND_GROUP(16, Method16, Method17, Method18, Method19, Method20, Method21, Method22, Method23,
			               UMF_PROJECT_GROUP_0, UMF_PROJECT_GROUP_1)
			UMF_BIND_GROUP(24, Method24, Method25, Method26, Method27, Method28, Method29, Method30, Method31,
			               UMF_PROJECT_GROUP_0, UMF_PROJECT_GROUP_1, UMF_PROJECT_GROUP_2)
			UMF_BIND_GROUP(32, Method32, Method33, Method34, Method35, Method36, Method37, Method38, Method39,
			               UMF_PROJECT_GROUP_0, UMF_PROJECT_GROUP_1, UMF_PROJECT_GROUP_2, UMF_PROJECT_GROUP_3)
			UMF_BIND_GROUP(40, Method40, Method41, Method42, Method43, Method44, Method45, Method46, Method47,
			               UMF_PROJECT_GROUP_0, UMF_PROJECT_GROUP_1, UMF_PROJECT_GROUP_2, UMF_PROJECT_GROUP_3,
			               UMF_PROJECT_GROUP_4)
			UMF_BIND_GROUP(48, Method48, Method49, Method50, Method51, Method52, Method53, Method54, Method55,
			               UMF_PROJECT_GROUP_0, UMF_PROJECT_GROUP_1, UMF_PROJECT_GROUP_2, UMF_PROJECT_GROUP_3,
			               UMF_PROJECT_GROUP_4, UMF_PROJECT_GROUP_5)
			UMF_BIND_GROUP(56, Method56, Method57, Method58, Method59, Method60, Method61, Method62, Method63,
			               UMF_PROJECT_GROUP_0, UMF_PROJECT_GROUP_1, UMF_PROJECT_GROUP_2, UMF_PROJECT_GROUP_3,
			               UMF_PROJECT_GROUP_4, UMF_PROJECT_GROUP_5, UMF_PROJECT_GROUP_6)
#undef UMF_PROJECT_GROUP_0
#undef UMF_PROJECT_GROUP_1
#undef UMF_PROJECT_GROUP_2
#undef UMF_PROJECT_GROUP_3
#undef UMF_PROJECT_GROUP_4
#undef UMF_PROJECT_GROUP_5
#undef UMF_PROJECT_GROUP_6
#undef UMF_PROJECT_GROUP_7
#undef UMF_BIND_GROUP
#undef UMF_BIND_TABLE
		}
	}

	/// Original borrowed table required by generated host-side views.
	const void* Native = nullptr;
	/// Typed adapters share the registration's lifetime.
	TArray<TFunction<EError(FProjectedCall&)>> Methods;
};
} // namespace Mod::API
