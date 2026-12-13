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

/// Identifies an outbound operation. Only the active host grants access.
struct FOperation
{
	FString Id;
	FString Signature;
	FString Shape;
};

/// Compiled override metadata, in guest callback index order. Scheduling
/// remains with the game. Operations and ordering are requests, never grants.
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

	/// Parses a bounded v1 description and matches every WASM class and
	/// callback one-to-one. Leaves this object empty on failure.
	bool Decode(TConstArrayView<uint8> Bytes, TConstArrayView<Env::FClassDesc> Classes, FString& OutError);
};

/// Reject native artifacts, implicit execution and unsupported storage before
/// compilation. Wasmtime validates the complete module and its function types.
bool CheckModule(TConstArrayView<uint8> Bytes, FString& OutError);

/// Decode one UTF-8 identifier, refusing truncated, embedded-NUL or lossy text.
bool ReadName(const uint8* Data, SIZE_T Length, FString& Out);

/// Require exact, case-sensitive runtime operation and projection identity.
bool Matches(const Env::FCallbackDesc& Left, const Env::FCallbackDesc& Right);
} // namespace Mod::Wasm
