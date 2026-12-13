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
/** @brief Game Thread projection for one already authorized target. All
 * views are borrowed for the call.
 */
struct MODAPI_API FProjectedCall
{
	/** @brief Generated methods recheck their exact permissions and mutability
	 * on this binding.
	 */
	const FObjectBinding& Target;
	/** @brief Unconsumed parameters. Full consumption is required before
	 * entering game code.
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

	/** @brief Decode one length-prefixed UTF-8 input, rejecting invalid or
	 * embedded nulls.
	 * @param Bytes Input cursor advanced past the encoded string.
	 * @param Out Receives the decoded text.
	 * @return True if the entire field is valid UTF-8 without embedded nulls.
	 */
	static bool ReadText(TConstArrayView<uint8>& Bytes, FString& Out);

	/** @brief Take one fixed-width value. Noncanonical bools and non-finite
	 * numbers fail.
	 * @tparam T Arithmetic type that determines the field width.
	 * @param Bytes Input cursor advanced only on success.
	 * @param Out Receives the decoded scalar on success.
	 * @return True if the field is present and has a valid representation.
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

	/** @brief Append a single projected return value, never an enclosing C++
	 * object.
	 * @tparam T Arithmetic result type of the generated method.
	 * @param Value Return value to append to the response.
	 * @return False for unsupported types or nonfinite numbers.
	 */
	template <class T> bool Write(const T& Value)
	{
		if constexpr (std::is_same_v<T, bool>)
		{
			Output.Add(Value ? 1 : 0);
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
		}
		else
		{
			return false;
		}
		return true;
	}

	/** @brief Transfer only the revocable binding from a generated object
	 * result.
	 * @tparam T Source type of the returned object view.
	 * @param View Game-issued view to publish to this receiver.
	 * @return True if the binding produced a nonzero token and it was written.
	 */
	template <class T> bool Write(const FModRuntimeObject<T>& View)
	{
		const uint64 Token = Publish(FViewFactory::GetBinding(View));
		return Token && Write(Token);
	}

	/** @brief Decode one generated parameter. Object arguments must already
	 * belong to this receiver.
	 * @tparam T Declared scalar, string or object pointer type.
	 * @param Out Receives the decoded value or resolved object.
	 * @return False if decoding or receiver-specific object resolution failed.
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

	/** @brief Invoke the original compiler-typed thunk only after validating the
	 * entire payload.
	 * @tparam TResult Payload type returned by the method, or void.
	 * @tparam TArgs Parameter types following the target binding.
	 * @param Method Typed game entry selected by the host.
	 * @return The call status after argument and result projection.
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
	/** @brief Existing opaque tables remain usable by the host but cannot be
	 * called by a guest.
	 * @param Table Borrowed host table with no guest adapters.
	 */
	FPublishedCalls(const void* Table) : Native(Table)
	{
	}
	/** @brief Bind an explicit generated method list of any length in API
	 * descriptor order.
	 * @pre The same game module owns the table and all methods through
	 * revocation.
	 * @tparam TMethods Function pointer types supplied by the generated module.
	 * @param Table Original game table borrowed for host views.
	 * @param Entries Typed functions in the same order as the descriptor.
	 * @return A table retaining a checked adapter slot for every supplied
	 * entry.
	 * @failure A missing method or a descriptor count mismatch rejects
	 * invocation.
	 */
	template <class... TMethods> static FPublishedCalls FromMethods(const void* Table, TMethods... Entries)
	{
		FPublishedCalls Result(Table);
		(Result.Add(Entries), ...);
		return Result;
	}
	/** @brief Capture typed aggregate fields while the generated module still
	 * knows their exact types.
	 * @tparam T Aggregate type emitted for the published methods.
	 * @param Table Borrowed aggregate whose members define the adapter order.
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
	/** @brief Select only a complete signature table. No guest bytes select a
	 * pointer or function type.
	 * @param Index Slot assigned by the generated descriptor.
	 * @param Count Expected number of published operations.
	 * @param Call Validated binding, input cursor and output buffer.
	 * @return The selected method's status, or a signature mismatch.
	 */
	EError Invoke(int32 Index, int32 Count, FProjectedCall& Call) const
	{
		return Methods.Num() == Count && Methods.IsValidIndex(Index) && Methods[Index] ? Methods[Index](Call)
		                                                                               : EError::SignatureMismatch;
	}

private:
	/** @brief Discard unsupported fields without shifting subsequent operation
	 * indices.
	 * @tparam T Unsupported field type whose slot must remain reserved.
	 */
	template <class T> void Add(T)
	{
		Methods.AddDefaulted();
	}
	/** @brief Keep the compiler-resolved function pointer in the owning game
	 * module.
	 * @tparam TResult Return payload type, or void.
	 * @tparam TArgs Typed arguments following the binding.
	 * @param Method Game function to adapt for the next table slot.
	 */
	template <class TResult, class... TArgs> void Add(TModResult<TResult> (*Method)(const FObjectBinding&, TArgs...))
	{
		Methods.Add([Method](FProjectedCall& Call) { return Call.Run(Method); });
	}

	/** @brief Check that every generated field can represent a function pointer.
	 * @tparam T Generated aggregate under consideration.
	 * @tparam I Indices providing one null initializer per candidate slot.
	 * @return True if the aggregate accepts that many null initializers.
	 */
	template <class T, size_t... I> static constexpr bool Accepts(std::index_sequence<I...>)
	{
		return requires { T{(static_cast<void>(I), nullptr)...}; };
	}

	/** @brief Adapt existing generated aggregates with up to 64 pointer fields.
	 * Larger tables use FromMethods. A missing adapter never enables a raw
	 * call.
	 * @tparam T Type of the generated method table.
	 * @param Table Aggregate to unpack in declaration order.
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
