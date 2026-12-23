// Copyright (c) 2026 Nelaric Contributors
/** @file ModWasmProtocol.h
 * @brief Wire constants shared by ModTool and the ModWASM backend.
 * The generator emits the guest declarations from these names. No UE or
 * Wasmtime types, host addresses or native object representations cross here.
 */
#pragma once

namespace Mod::Wasm::Protocol
{
/** @brief All lengths, indices and wasm32 offsets are unsigned little-endian
 * i32. Instance identities are opaque i64 values chosen by the host. A
 * negative byte count means failure. Status-only exports return zero on
 * success.
 */
inline constexpr unsigned Version = 1;
/// Maximum bytes owned by one transfer, including its framing.
inline constexpr unsigned MaxBytes = 1024 * 1024;
/// One independent scratch buffer per active dispatch, plus preparation.
inline constexpr unsigned MaxDepth = 8;
/// The only import namespace accepted by the runtime.
inline constexpr char Module[] = "umf.v1";
/** @brief Compiler-independent description. 'i' denotes i32 and 'l' denotes
 * i64. Every function returns one i32, except the optional reactor
 * initializer.
 */
struct FFunction
{
	const char* Name;
	const char* Parameters;
};

/** @brief Invoke(slot, input, length, output, capacity) and Next(input,
 * length, output, capacity).
 */
inline constexpr FFunction Invoke{"invoke", "iiiii"};
inline constexpr FFunction Next{"next", "iiii"};
/** @brief Init returns the wire version. Buffer(depth, size) returns a
 * temporary offset. Describe writes a counted list of API bindings and
 * class records. Dispatch(instance, callback, offset, input length,
 * capacity) uses an in/out buffer. Destroy consumes the object identity.
 * Shutdown releases module state.
 */
inline constexpr FFunction Init{"umf_init", ""};
inline constexpr FFunction Buffer{"umf_buffer", "ii"};
inline constexpr FFunction Describe{"umf_describe", "ii"};
inline constexpr FFunction Dispatch{"umf_dispatch", "liiii"};
inline constexpr FFunction Destroy{"umf_destroy", "l"};
inline constexpr FFunction Shutdown{"umf_shutdown", ""};
inline constexpr FFunction Exports[]{Init, Buffer, Describe, Dispatch, Destroy, Shutdown};
/// Each concrete class additionally exports a factory taking its instance ID.
inline constexpr char FactoryPrefix[] = "umf_create_";
/** @brief Dedicated callback index outside ordinary bindings and high-bit
 * delegate IDs.
 */
inline constexpr unsigned ServiceDispatch = 0x40000000u;
/// Dedicated asset slot outside the contiguous legacy service and API slots.
inline constexpr unsigned AssetCall = 0x40000001u;
/** @brief Async completions carry a ticket and a result token.
 * Zero reports load failure. All bits set drops a cancelled callback.
 */
inline constexpr unsigned AssetDispatch = 0x40000001u;
/// Explicit SDK lifecycle root and callback identity for zero-argument events.
inline constexpr char InstanceType[] = "/Script/ModEnv.ModInstance";
inline constexpr char LifecycleSignature[] = "umf.lifecycle.v1";
/** @brief Reserved slots go to the current context under Stage=SDK. The
 * remaining slots are fixed at Prepare from the module's ordered API
 * ID/signature list. The host still authorizes every request independently
 * of this list.
 */
inline constexpr const char* Services[]{"Log",
                                        "FindObject",
                                        "LoadClass",
                                        "CreateObject",
                                        "FindPlayerProvider",
                                        "ValidateReference",
                                        "RetainReference",
                                        "ReleaseReference",
                                        "Subscribe",
                                        "Unsubscribe",
                                        "ServiceCall"};
inline constexpr unsigned ServiceCount = sizeof(Services) / sizeof(Services[0]);
inline constexpr char ServiceSignature[] = "umf.sdk.v1";
/** @brief Callback action codes. The response contains an action byte
 * followed by the projected replacement only for Write or Stop. Next uses
 * bare values.
 */
inline constexpr unsigned Continue = 0, Write = 1, Stop = 2;
} // namespace Mod::Wasm::Protocol
