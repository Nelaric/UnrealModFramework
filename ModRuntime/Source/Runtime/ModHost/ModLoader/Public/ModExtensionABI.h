// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionABI.h
 * @brief Shared status codes and data records for the generated host and
 * game adapters.
 * @details These records remain local to the host. Their pointers never
 * cross a WASM boundary.
 * @warning Keep data layouts and the calling convention in sync with
 * generated game bindings.
 * @details Part of the ModLoader module.
 */
#ifndef UMF_MOD_EXTENSION_ABI_H
#define UMF_MOD_EXTENSION_ABI_H

#include <stdint.h>

#if defined(_WIN32)
/// Selects the published calling convention for extension ABI entries.
#define UMF_EXTENSION_CALL __cdecl
#else
/// Selects the published calling convention for extension ABI entries.
#define UMF_EXTENSION_CALL
#endif

#ifdef __cplusplus
extern "C"
{
#endif

	/// Native extension status values.
	typedef enum UMF_ExtensionStatus
	{
		/// Call succeeded.
		UMF_ExtensionOk = 0,
		/// The entry point requires the Game Thread.
		UMF_ExtensionWrongThread = 1,
		/// The session, binding, or continuation has expired.
		UMF_ExtensionExpired = 2,
		/// The extension or object type is unavailable.
		UMF_ExtensionUnknown = 3,
		/// The descriptor does not match the generated contract.
		UMF_ExtensionSignature = 4,
		/// The requested object cannot be used.
		UMF_ExtensionUnavailable = 5,
		/// The object or invocation belongs to another scope.
		UMF_ExtensionScope = 6,
		/// The host has not granted the requested capability.
		UMF_ExtensionDenied = 7,
		/// The requested write requires a writable object projection.
		UMF_ExtensionReadOnly = 8,
		/// The input or callback reply is invalid.
		UMF_ExtensionInvalid = 9,
		/// The operation or continuation was already entered.
		UMF_ExtensionReentrant = 10,
		/// The World has not opened extension dispatch.
		UMF_ExtensionNotReady = 11,
		/// The requested subscription conflicts with the plan.
		UMF_ExtensionConflict = 12,
		/// The World event queue reached its bound.
		UMF_ExtensionQueueFull = 13,
		/// The callback returned a failure.
		UMF_ExtensionCallbackFailed = 14
	} UMF_ExtensionStatus;

	/// Stage IDs accepted by the registration table.
	typedef enum UMF_ExtensionStage
	{
		/// Runs before the original operation.
		UMF_ExtensionPre = 0,
		/// Runs after successful execution.
		UMF_ExtensionPost = 1,
		/// Observes an event payload.
		UMF_ExtensionEvent = 2,
		/// Executes or wraps the original operation.
		UMF_ExtensionOn = 3
	} UMF_ExtensionStage;

	/// Capabilities requested by a registered handler.
	typedef enum UMF_ExtensionOperation
	{
		/// Observes the current value.
		UMF_ExtensionObserve = 0,
		/// Offers a complete replacement input.
		UMF_ExtensionModifyInput = 1,
		/// Ends execution and supplies a cancellation result.
		UMF_ExtensionCancel = 2,
		/// Offers a complete replacement result.
		UMF_ExtensionModifyResult = 4,
		/// Runs the continuation once.
		UMF_ExtensionWrap = 8,
		/// Provides the operation result.
		UMF_ExtensionReplace = 16
	} UMF_ExtensionOperation;

	/// Decisions a callback may write into its reply.
	typedef enum UMF_ExtensionAction
	{
		/// Keeps the current value.
		UMF_ExtensionContinue = 0,
		/// Commits the supplied output value.
		UMF_ExtensionWrite = 1,
		/// Cancels the operation and returns the supplied result.
		UMF_ExtensionStop = 2
	} UMF_ExtensionAction;

#pragma pack(push, 8)

	/// A borrowed UTF-8 string with an explicit byte count.
	typedef struct UMF_NativeString
	{
		/// Stores the text used by the UMF native string.
		const char* Data;
		/// Records the size selected for the UMF native string.
		uint32_t Size;
	} UMF_NativeString;

	/// A revocable game view owned by an authorized caller context.
	typedef struct UMF_NativeObjectHandle
	{
		/// Records the context selected for the UMF native object handle.
		uint64_t Context;
		/// Records the object selected for the UMF native object handle.
		uint64_t Object;
	} UMF_NativeObjectHandle;

	/// Operations on game-defined object aliases.
	typedef enum UMF_NativeObjectOperation
	{
		/// Resolves the live object offered by an authorized alias.
		UMF_NativeFindObject = 0,
		/// Loads the approved class of an alias.
		UMF_NativeLoadClass = 1,
		/// Constructs an object through an alias that grants creation.
		UMF_NativeCreateObject = 2,
		/// Obtains the scope of an authorized local-player provider.
		UMF_NativeFindPlayerProvider = 3
	} UMF_NativeObjectOperation;

	/// Validation and strong leases for game object handles.
	typedef enum UMF_NativeReferenceOperation
	{
		/// Checks a view's caller, World scope and object lifetime.
		UMF_NativeValidateReference = 0,
		/// Acquires a host-approved strong lease.
		UMF_NativeRetainReference = 1,
		/// Releases one previously acquired strong lease.
		UMF_NativeReleaseReference = 2
	} UMF_NativeReferenceOperation;

	/// Operations on the native Mod's own objects and descriptors.
	typedef enum UMF_NativeReflectionOperation
	{
		/// Lists the session's live Mod object identities and types.
		UMF_NativeListObjects = 0,
		/// Describes the Mod type named or selected by the request.
		UMF_NativeDescribeType = 1,
		/// Reads one declared property as a tagged value.
		UMF_NativeReadProperty = 2,
		/// Writes one declared property using a tagged value.
		UMF_NativeWriteProperty = 3,
		/// Invokes an explicitly reflected Mod function.
		UMF_NativeInvokeFunction = 4,
		/// Encodes a versioned archive of Mod-owned property values.
		UMF_NativeSaveObject = 5,
		/// Validates and restores values from a Mod archive.
		UMF_NativeRestoreObject = 6
	} UMF_NativeReflectionOperation;

	/// Borrowed inputs to a Mod-owned reflection or archive operation.
	typedef struct UMF_NativeReflectionRequestV0
	{
		/// Byte size of the structure supplied by this ABI participant.
		uint32_t StructSize;
		/// Operation ID from the native extension contract.
		uint32_t Operation;
		/// Records the object selected for the UMF native reflection request v 2.
		uint64_t Object;
		/// Name by which this record is identified in the native extension ABI.
		UMF_NativeString Name;
		/// Address of the data accessed through the UMF native reflection request v 2.
		const uint8_t* Data;
		/// Records the data size selected for the UMF native reflection request v 2.
		uint32_t DataSize;
		/// Records the flags selected for the UMF native reflection request v 2.
		uint32_t Flags;
	} UMF_NativeReflectionRequestV0;

	/// A host-owned buffer for reflection output.
	typedef struct UMF_NativeReflectionReplyV0
	{
		/// Byte size of the structure supplied by this ABI participant.
		uint32_t StructSize;
		/// Records the capacity selected for the UMF native reflection reply v 2.
		uint32_t Capacity;
		/// Address of the data accessed through the UMF native reflection reply v 2.
		uint8_t* Data;
		/// Records the size selected for the UMF native reflection reply v 2.
		uint32_t Size;
		/// Reserved storage that the sender initializes to zero.
		uint32_t Reserved;
	} UMF_NativeReflectionReplyV0;

#pragma pack(pop)

#ifdef __cplusplus
}
#endif
#endif
