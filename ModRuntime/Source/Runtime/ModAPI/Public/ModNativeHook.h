// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeHook.h
 * @brief Defines the runtime interface used by generated Hook wrappers.
 * @details Part of the ModAPI module.
 */
#pragma once

#include "CoreGlobals.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "ModExtensionSubsystem.h"

#include <tuple>
#include <type_traits>

namespace Mod::Extension
{
/** @brief Dispatches the generated native Hook packet for one call.
 * @details The wire layout concatenates one field per argument and
 * one result field. Void Hooks reserve a byte in the result slot.
 * @tparam TResult Result type or value selected by the caller.
 * @tparam TArguments Arguments type or value selected by the caller.
 */
template <class TResult, class... TArguments> struct TNativeHook
{
	/// Type used for arguments in the generated API and extension runtime.
	using FArguments = std::tuple<TArguments...>;
	/// Type used for wire result in the generated API and extension runtime.
	using FWireResult = std::conditional_t<std::is_void_v<TResult>, uint8, TResult>;
	/// Records the input size selected for the native hook.
	static constexpr int32 InputSize = (0 + ... + sizeof(TArguments));
	/// Total packet byte count expected by dispatch and continuation.
	static constexpr int32 Size = InputSize + sizeof(FWireResult);

	/** @brief Runs a Hook against its source and original operation.
	 * @param Source Live object that owns the dispatch context.
	 * @param Id Published Hook ID.
	 * @param Original Original synchronous operation, borrowed for this call.
	 * @param Arguments Generated input arguments.
	 * @return For non-void Hooks, the validated result or a default value.
	 * @details Unpackable initial inputs bypass dispatch. A readable result
	 * can survive a later dispatch error if the operation committed.
	 */
	static TResult Dispatch(UObject& Source, FName Id, TFunctionRef<TResult(TArguments...)> Original,
	                        TArguments... Arguments)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumZeroed(Size);
		int32 Offset = 0;
		const auto WriteInput = [&](const auto& Value)
		{
			Write(Bytes.GetData() + Offset, Value);
			Offset += sizeof(Value);
		};
		(WriteInput(Arguments), ...);
		const auto ValidateInput = [](const FPayload& Packet)
		{
			FArguments Inputs;
			return ReadInputs(Packet, Inputs);
		};
		const auto ValidateResult = [](const FPayload& Packet)
		{
			FWireResult Value{};
			return ReadResult(Packet, Value);
		};
		auto Packet = FPayload::FromNativeCall(MoveTemp(Bytes));
		if (!ValidateInput(Packet))
		{
			return Original(Arguments...);
		}
		const auto Core = [&Original](const FPayload& Input) -> TCoreResult<FPayload>
		{
			FArguments Effective;
			if (!ReadInputs(Input, Effective))
			{
				return {{}, Mod::API::EError::InvalidArgument};
			}
			if constexpr (std::is_void_v<TResult>)
			{
				std::apply(Original, Effective);
				return {Input, Mod::API::EError::None, true};
			}
			else
			{
				const auto Value = std::apply(Original, Effective);
				const auto InputBytes = Input.GetNativeCall();
				TArray<uint8> Output(InputBytes.GetData(), InputBytes.Num());
				Write(Output.GetData() + InputSize, Value);
				return {FPayload::FromNativeCall(MoveTemp(Output)), Mod::API::EError::None, true};
			}
		};
		FEndpoint Endpoint;
		const auto Result = UModExtensionSubsystem::InvokeScalar<FPayload>(Source, Id, Endpoint, MoveTemp(Packet), Core,
		                                                                   ValidateInput, ValidateResult);
		if (Result.Error != Mod::API::EError::None)
		{
			UE_LOG(LogTemp, Warning, TEXT("%s failed (%d), committed=%d."), *Id.ToString(),
			       static_cast<int32>(Result.Error), Result.bCommitted);
		}
		if constexpr (!std::is_void_v<TResult>)
		{
			TResult Value{};
			return (Result.Error == Mod::API::EError::None || Result.bCommitted) && ReadResult(Result.Value, Value)
			           ? Value
			           : TResult{};
		}
	}

private:
	/** @brief Encodes the scalar value into its native Hook packet slot.
	 * @param Data Input supplied for the generated API and extension runtime.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @tparam T Value type carried or operated on by this template.
	 */
	template <class T> static void Write(uint8* Data, T Value)
	{
		if constexpr (std::is_same_v<T, bool>)
		{
			*Data = Value ? 1 : 0;
		}
		else
		{
			FMemory::Memcpy(Data, &Value, sizeof(Value));
		}
	}

	/** @brief Decodes a scalar and rejects invalid wire representations.
	 * @param Data Input supplied for the generated API and extension runtime.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @tparam T Value type carried or operated on by this template.
	 * @return True when the scalar representation passes its value checks.
	 */
	template <class T> static bool Read(const uint8* Data, T& Value)
	{
		if constexpr (std::is_same_v<T, bool>)
		{
			Value = *Data != 0;
			return *Data <= 1;
		}
		else
		{
			FMemory::Memcpy(&Value, Data, sizeof(Value));
			if constexpr (std::is_floating_point_v<T>)
			{
				return FMath::IsFinite(Value);
			}
			else
			{
				return true;
			}
		}
	}

	/** @brief Decodes the input portion of the generated Hook packet.
	 * @param Packet Packet supplied for the current operation.
	 * @param Inputs Inputs supplied for the current operation.
	 * @return Whether the native hook accepted the requested operation.
	 */
	static bool ReadInputs(const FPayload& Packet, FArguments& Inputs)
	{
		const auto Bytes = Packet.GetNativeCall();
		if (Bytes.Num() != Size)
		{
			return false;
		}
		int32 Offset = 0;
		const auto ReadInput = [&](auto& Value)
		{
			const bool bValid = Read(Bytes.GetData() + Offset, Value);
			Offset += sizeof(Value);
			return bValid;
		};
		return std::apply([&](auto&... Values) { return (ReadInput(Values) && ...); }, Inputs);
	}

	/** @brief Decodes the result only when the packet size matches.
	 * @param Packet Packet supplied for the current operation.
	 * @param Result Result record associated with the operation.
	 * @return True when layout and result decoding both succeed.
	 */
	static bool ReadResult(const FPayload& Packet, FWireResult& Result)
	{
		const auto Bytes = Packet.GetNativeCall();
		return Bytes.Num() == Size && Read(Bytes.GetData() + InputSize, Result);
	}
};
} // namespace Mod::Extension
