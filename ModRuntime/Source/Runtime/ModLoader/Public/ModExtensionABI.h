// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionABI.h */
#ifndef UMF_MOD_EXTENSION_ABI_H
#define UMF_MOD_EXTENSION_ABI_H

#include <stdint.h>

#if defined(_WIN32)
#define UMF_EXTENSION_CALL __cdecl
#define UMF_EXTENSION_EXPORT __declspec(dllexport)
#else
#define UMF_EXTENSION_CALL
#define UMF_EXTENSION_EXPORT __attribute__((visibility("default")))
#endif

#define UMF_EXTENSION_ABI_VERSION 1u
#define UMF_EXTENSION_ENTRY "UMF_RegisterExtensionsV1"
#define UMF_NATIVE_SDK_ABI_VERSION 2u
#define UMF_NATIVE_SDK_ENTRY "UMF_RegisterExtensionsV2"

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
		/// The projected object grants read access.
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

	/// Stage numbers and bit flags used by registration.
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

	/// A callback-local value and its authorized object context.
	typedef struct UMF_ExtensionCallV1
	{
		uint32_t StructSize;
		uint32_t ValueSize;
		uint64_t ObjectContext;
		uint64_t Next;
		const void* Value;
	} UMF_ExtensionCallV1;

	/// Host-owned output storage, zeroed before callback entry.
	typedef struct UMF_ExtensionReplyV1
	{
		uint32_t StructSize;
		uint32_t Action;
		uint32_t Committed;
		uint32_t Reserved;
		uint32_t ValueSize;
		void* Value;
	} UMF_ExtensionReplyV1;

	/// Executes one Game Thread callback.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_ExtensionCallbackV1)(uint64_t User, const UMF_ExtensionCallV1* Call,
	                                                              UMF_ExtensionReplyV1* Reply);

	/// An SDK contract and subscription owned by this session.
	typedef struct UMF_ExtensionRegistrationV1
	{
		uint32_t StructSize;
		uint32_t Stage;
		uint32_t Operations;
		int32_t Priority;
		const char* Id;
		const char* Signature;
		const char* Key;
		uint64_t User;
		UMF_ExtensionCallbackV1 Callback;
	} UMF_ExtensionRegistrationV1;

	/// Host functions for a native extension session.
	typedef struct UMF_ExtensionHostV1
	{
		uint32_t StructSize;
		uint32_t Version;
		uint32_t(UMF_EXTENSION_CALL* Register)(uint64_t Session, const UMF_ExtensionRegistrationV1*, uint64_t* Token);
		uint32_t(UMF_EXTENSION_CALL* Unregister)(uint64_t Session, uint64_t Token);
		uint32_t(UMF_EXTENSION_CALL* Next)(uint64_t Next, const void* Input, uint32_t Size, void* Output,
		                                   uint32_t* Committed);
		void*(UMF_EXTENSION_CALL* FindHostQuery)(const char* Module, const char* Symbol);
	} UMF_ExtensionHostV1;

	/// Called after all callback frames for this session have drained.
	typedef void(UMF_EXTENSION_CALL* UMF_ExtensionCloseV1)(uint64_t User);

	/// Optional per-World teardown returned by the registration export.
	typedef struct UMF_ExtensionSessionV1
	{
		uint32_t StructSize;
		uint32_t Reserved;
		uint64_t User;
		UMF_ExtensionCloseV1 Close;
	} UMF_ExtensionSessionV1;

	/// Registers the extension's World callbacks and returns its session teardown.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_ExtensionEntryV1)(const UMF_ExtensionHostV1* Host, uint64_t Session,
	                                                           UMF_ExtensionSessionV1* Out);

	/// A native SDK callback, with a separately authorized source view.
	typedef struct UMF_ExtensionCallV2
	{
		uint32_t StructSize;
		uint32_t ValueSize;
		uint64_t Session;
		uint64_t ObjectContext;
		uint64_t SourceObject;
		uint64_t Next;
		const void* Value;
	} UMF_ExtensionCallV2;

	/// Executes one Game Thread callback using a borrowed call frame.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_ExtensionCallbackV2)(uint64_t User, const UMF_ExtensionCallV2* Call,
	                                                              UMF_ExtensionReplyV1* Reply);

	/// A native SDK subscription with optional explicit ordering constraints.
	typedef struct UMF_ExtensionRegistrationV2
	{
		uint32_t StructSize;
		uint32_t Stage;
		uint32_t Operations;
		int32_t Priority;
		const char* Id;
		const char* Signature;
		const char* Key;
		uint64_t User;
		UMF_ExtensionCallbackV2 Callback;
		const char* const* Before;
		const char* const* After;
		uint32_t BeforeCount;
		uint32_t AfterCount;
	} UMF_ExtensionRegistrationV2;

	/// A V2 subscription restricted to a Blueprint receiver of an inherited Hook or Event.
	typedef struct UMF_ExtensionSourceRegistrationV2
	{
		/// Sets StructSize to sizeof(UMF_ExtensionSourceRegistrationV2).
		UMF_ExtensionRegistrationV2 Registration;
		/// Published World type ID of the Blueprint receiver.
		const char* SourceTypeId;
	} UMF_ExtensionSourceRegistrationV2;

	/// A borrowed UTF-8 string with an explicit byte count.
	typedef struct UMF_NativeString
	{
		const char* Data;
		uint32_t Size;
	} UMF_NativeString;

	/// Lifecycle phases after successful registration and World preparation.
	typedef enum UMF_NativeLifecycle
	{
		/// The native instance was registered successfully.
		UMF_NativeLoadCompleted = 0,
		/// The World extension plan is ready.
		UMF_NativeWorldReady = 1
	} UMF_NativeLifecycle;

	/// Receives a lifecycle notification on the Game Thread.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_NativeNotifyV2)(uint64_t User, uint32_t Phase);

	/// A revocable game view owned by an authorized caller context.
	typedef struct UMF_NativeObjectHandle
	{
		uint64_t Context;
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
	typedef struct UMF_NativeReflectionRequestV2
	{
		uint32_t StructSize;
		uint32_t Operation;
		uint64_t Object;
		UMF_NativeString Name;
		const uint8_t* Data;
		uint32_t DataSize;
		uint32_t Flags;
	} UMF_NativeReflectionRequestV2;

	/// A host-owned buffer for reflection output.
	typedef struct UMF_NativeReflectionReplyV2
	{
		uint32_t StructSize;
		uint32_t Capacity;
		uint8_t* Data;
		uint32_t Size;
		uint32_t Reserved;
	} UMF_NativeReflectionReplyV2;

	/// Inspects or changes objects owned by the supplied native session.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_NativeReflectV2)(uint64_t User,
	                                                          const UMF_NativeReflectionRequestV2* Request,
	                                                          UMF_NativeReflectionReplyV2* Reply);

	/// The native SDK host interface for one World session.
	typedef struct UMF_ExtensionHostV2
	{
		uint32_t StructSize;
		uint32_t Version;
		uint32_t(UMF_EXTENSION_CALL* Register)(uint64_t Session, const UMF_ExtensionRegistrationV2*, uint64_t* Token);
		uint32_t(UMF_EXTENSION_CALL* Unregister)(uint64_t Session, uint64_t Token);
		uint32_t(UMF_EXTENSION_CALL* Next)(uint64_t Next, const void* Input, uint32_t Size, void* Output,
		                                   uint32_t* Committed);
		void*(UMF_EXTENSION_CALL* FindHostQuery)(const char* Module, const char* Symbol);
		uint32_t(UMF_EXTENSION_CALL* Log)(uint64_t Session, UMF_NativeString Message);
		uint32_t(UMF_EXTENSION_CALL* ResolveObject)(uint64_t Session, uint32_t Operation, UMF_NativeString Alias,
		                                            UMF_NativeString Type, UMF_NativeObjectHandle* Out);
		uint32_t(UMF_EXTENSION_CALL* Reference)(uint64_t Session, uint32_t Operation, UMF_NativeObjectHandle Object);
		uint32_t(UMF_EXTENSION_CALL* ObjectPath)(uint64_t Session, UMF_NativeObjectHandle Object, uint32_t Writable,
		                                         char* Buffer, uint32_t Capacity, uint32_t* OutSize);
	} UMF_ExtensionHostV2;

	/// Notifications and teardown owned by the native library.
	typedef struct UMF_ExtensionSessionV2
	{
		uint32_t StructSize;
		uint32_t Version;
		uint64_t User;
		UMF_ExtensionCloseV1 Close;
		UMF_NativeNotifyV2 Notify;
		UMF_NativeReflectV2 Reflect;
	} UMF_ExtensionSessionV2;

	/// Registers a native SDK World session against a compatible host table.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_ExtensionEntryV2)(const UMF_ExtensionHostV2* Host, uint64_t Session,
	                                                           UMF_ExtensionSessionV2* Out);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif
#endif
