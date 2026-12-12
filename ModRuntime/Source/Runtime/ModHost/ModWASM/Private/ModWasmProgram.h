// Copyright (c) 2026 Nelaric Contributors
/** @file ModWasmProgram.h
 * @brief Checked module limits and owned implementation metadata.
 */
#pragma once

#include "ModEnv.h"
#include "ModWasmProtocol.h"

namespace Mod::Wasm
{
/// The store limiter enforces these bounds even without a declared maximum.
inline constexpr uint32 MaxPages = 1024;
inline constexpr uint32 MaxElements = 16384;
inline constexpr uint32 MaxImports = 2;

/** @brief Decodes one little-endian word from a WASM v1 byte stream.
 * @param Bytes Unaligned input advanced by four bytes on success.
 * @param Value Receives the unsigned bit pattern.
 * @return False without consuming input if the word is truncated.
 */
inline bool ReadWord(TConstArrayView<uint8>& Bytes, uint32& Value)
{
	if (Bytes.Num() < 4)
	{
		return false;
	}
	// Widen before shifting so the high bit never enters a signed int.
	Value = uint32(Bytes[0]) | uint32(Bytes[1]) << 8 | uint32(Bytes[2]) << 16 | uint32(Bytes[3]) << 24;
	Bytes = Bytes.RightChop(4);
	return true;
}

/// Identifies an outbound operation. Only the active host grants access.
struct FOperation
{
	FString Id;
	FString Signature;
	FString Shape;
};

/** @brief Compiled override metadata, in guest callback index order.
 * Scheduling remains with the game. Operations and ordering are requests,
 * never grants.
 */
struct FCallback
{
	Env::FCallbackDesc Binding;
	uint32 Width = 0;
	uint32 Operations = 0;
	int32 Priority = 0;
	TArray<FString> Before;
	TArray<FString> After;
};

/// A compiled class compared with a full copy of the admitted declaration.
struct FImplementation
{
	Env::FClassDesc Class;
	TArray<FCallback> Callbacks;
};

/// Owns the strings copied from guest memory for the store's lifetime.
struct FProgram
{
	TArray<FOperation> APIs;
	TArray<FImplementation> Implementations;

	/** @brief Parse a bounded v1 description and match every WASM class and
	 * callback one-to-one.
	 * @param Bytes Borrowed implementation metadata from guest memory.
	 * @param Classes Approved package declarations, including non-WASM classes.
	 * @param OutError Reason for invalid metadata or a declaration mismatch.
	 * @return True after copying the matched program. Failure leaves this
	 * object empty.
	 */
	bool Decode(TConstArrayView<uint8> Bytes, TConstArrayView<Env::FClassDesc> Classes, FString& OutError);
};

/** @brief Reject native artifacts, implicit execution and unsupported
 * storage before compilation.
 * @details Wasmtime validates the complete module and its function types.
 * @param Bytes Borrowed raw WASM module.
 * @param OutError Reason the module failed the format or resource checks.
 * @return True if the module may proceed to compilation.
 */
bool CheckModule(TConstArrayView<uint8> Bytes, FString& OutError);

/** @brief Decode one bounded UTF-8 identifier without loss.
 * @param Data Borrowed start of the encoded name.
 * @param Length Exact byte count from 1 through 4096, excluding any
 * terminator.
 * @param Out Decoded identifier, unchanged on failure.
 * @return False for missing, oversized, truncated, embedded-NUL or lossy
 * text.
 */
bool ReadName(const uint8* Data, SIZE_T Length, FString& Out);

/** @brief Compare the case-sensitive identity of two callback bindings.
 * @param Left First operation, projection signature and stage.
 * @param Right Binding to compare against Left.
 * @return True when all three identifiers match. Scheduling is ignored.
 */
bool Matches(const Env::FCallbackDesc& Left, const Env::FCallbackDesc& Right);
} // namespace Mod::Wasm
