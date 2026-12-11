// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionABI.h
 * @brief C ABI for native Mod lifecycle, World registration and dispatch.
 * @details Host and Mod exchange versioned records, bounded buffers and
 * opaque handles. Use the definitions for the selected registration ABI.
 *
 * @warning Preserve published layouts and calling conventions. Each side
 * owns its allocations and handles C++ exceptions internally.
 * @details Part of the ModLoader module.
 */
#ifndef UMF_MOD_EXTENSION_ABI_H
#define UMF_MOD_EXTENSION_ABI_H

#include <stdint.h>

#if defined(_WIN32)
/// Selects the published calling convention for extension ABI entries.
#define UMF_EXTENSION_CALL __cdecl
/// Makes an extension registration symbol visible to the host.
#define UMF_EXTENSION_EXPORT __declspec(dllexport)
#else
/// Selects the published calling convention for extension ABI entries.
#define UMF_EXTENSION_CALL
/// Makes an extension registration symbol visible to the host.
#define UMF_EXTENSION_EXPORT __attribute__((visibility("default")))
#endif

/// Layout version of the native World callback table.
#define UMF_NATIVE_SDK_ABI_VERSION 0u
/// Layout version of the game-instance entry point and callbacks.
#define UMF_GAME_INSTANCE_ABI_VERSION 0u
#define UMF_GAME_INSTANCE_ENTRY "UMF_OpenGameInstanceV0"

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

	/** @brief Host-owned reply initialized to Continue for each call.
	 * @details Write output bytes to Value for Write or Stop. Keep StructSize,
	 * Value and ValueSize as supplied by the host. Use 0 or 1 for Committed
	 * and leave Reserved zero.
	 */
	typedef struct UMF_ExtensionReplyV0
	{
		/// Byte size of the structure supplied by this ABI participant.
		uint32_t StructSize;
		/// Requested action from the published callback reply enum.
		uint32_t Action;
		/// Whether the output represents a committed result.
		uint32_t Committed;
		/// Reserved storage that the sender initializes to zero.
		uint32_t Reserved;
		/// Number of bytes in the associated payload buffer.
		uint32_t ValueSize;
		/// Host-owned buffer for an output supplied by the Mod.
		void* Value;
	} UMF_ExtensionReplyV0;

	/** @brief Tears down the session after its callback frames drain.
	 * @details Stop any work owned by the Mod before returning. The host may
	 * release the library after teardown.
	 */
	typedef void(UMF_EXTENSION_CALL* UMF_ExtensionCloseV0)(uint64_t User);

	/** @brief Borrowed World call frame for one native SDK callback.
	 * @details ValueSize counts bytes. SourceObject is zero when the
	 * invocation has no separately authorized source view. Next is zero
	 * when no continuation is offered.
	 *
	 * @par Lifetime
	 * Borrow the value, source view and continuation only for this call.
	 */
	typedef struct UMF_ExtensionCallV0
	{
		/// Byte size of the structure supplied by this ABI participant.
		uint32_t StructSize;
		/// Number of bytes in the associated payload buffer.
		uint32_t ValueSize;
		/// Host-issued token identifying the active World session.
		uint64_t Session;
		/// Opaque context issued by the host for this invocation.
		uint64_t ObjectContext;
		/// Authorized source view token, or zero when unavailable.
		uint64_t SourceObject;
		/// Continuation token, or zero when the call offers none.
		uint64_t Next;
		/// Borrowed payload buffer for this call frame.
		const void* Value;
	} UMF_ExtensionCallV0;

	/// Executes one Game Thread callback using a borrowed call frame.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_ExtensionCallbackV0)(uint64_t User, const UMF_ExtensionCallV0* Call,
	                                                              UMF_ExtensionReplyV0* Reply);

	/** @brief Registers a World handler and its explicit ordering constraints.
	 * @details Before and After describe constraints against published
	 * handler keys. Their counts give the number of entries in each array.
	 */
	typedef struct UMF_ExtensionRegistrationV0
	{
		/// Byte size of the structure supplied by this ABI participant.
		uint32_t StructSize;
		/// Published dispatch stage selected by this handler.
		uint32_t Stage;
		/// Mask of operations requested by this handler.
		uint32_t Operations;
		/// Priority value applied alongside handler ordering constraints.
		int32_t Priority;
		/// UTF-8 identifier from the generated extension contract.
		const char* Id;
		/// UTF-8 signature recorded in the generated contract.
		const char* Signature;
		/// UTF-8 handler key used by ordering constraints.
		const char* Key;
		/// Mod-owned callback state passed through by the host.
		uint64_t User;
		/// Mod callback entered with a borrowed invocation frame.
		UMF_ExtensionCallbackV0 Callback;
		/// Requested predecessor relations expressed as handler keys.
		const char* const* Before;
		/// Requested successor relations expressed as handler keys.
		const char* const* After;
		/// Number of handler keys in the Before array.
		uint32_t BeforeCount;
		/// Number of handler keys in the After array.
		uint32_t AfterCount;
		/// Published World source type for an inherited handler, or null for the declared source.
		const char* SourceTypeId;
	} UMF_ExtensionRegistrationV0;

	/// A borrowed UTF-8 string with an explicit byte count.
	typedef struct UMF_NativeString
	{
		/// Stores the text used by the UMF native string.
		const char* Data;
		/// Records the size selected for the UMF native string.
		uint32_t Size;
	} UMF_NativeString;

	/// Delivers the World Ready notification on the Game Thread.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_NativeWorldReadyV0)(uint64_t User);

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

	/// Inspects or changes objects owned by the supplied native session.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_NativeReflectV0)(uint64_t User,
	                                                          const UMF_NativeReflectionRequestV0* Request,
	                                                          UMF_NativeReflectionReplyV0* Reply);

	/** @brief Host functions exposed to a World session.
	 * @par Threading
	 * Call on the Game Thread. For session-bound functions, pass the token
	 * issued to the World open callback.
	 */
	typedef struct UMF_ExtensionHostV0
	{
		/// Byte size of the structure supplied by this ABI participant.
		uint32_t StructSize;
		/// Version of the host function table.
		uint32_t Version;
		/** @brief Registers a World handler and its ordering constraints.
		 * @param Session Token issued to the World open callback.
		 * @param Token Receives the subscription token on success.
		 * @return Extension status for the registration.
		 */
		uint32_t(UMF_EXTENSION_CALL* Register)(uint64_t Session, const UMF_ExtensionRegistrationV0*, uint64_t* Token);
		/** @brief Removes a subscription owned by this session.
		 * @param Session Session that registered the handler.
		 * @param Token Subscription token returned by Register.
		 * @return Extension status for the removal.
		 */
		uint32_t(UMF_EXTENSION_CALL* Unregister)(uint64_t Session, uint64_t Token);
		/** @brief Runs the continuation offered by the current callback.
		 * @param Next Borrowed single-use continuation token.
		 * @param Input Encoded input for the underlying operation.
		 * @param Size Size of the value buffer in bytes.
		 * @param Output Writable buffer for the continuation result.
		 * @param Committed Receives 1 when the operation commits its result.
		 * @return Extension status for the continuation.
		 */
		uint32_t(UMF_EXTENSION_CALL* Next)(uint64_t Next, const void* Input, uint32_t Size, void* Output,
		                                   uint32_t* Committed);
		/** @brief Looks up a query registered by the runtime host.
		 * @param Module Null-terminated UTF-8 module name.
		 * @param Symbol Null-terminated UTF-8 name of the registered query.
		 * @return Borrowed query address, or nullptr if lookup fails.
		 */
		void*(UMF_EXTENSION_CALL* FindHostQuery)(const char* Module, const char* Symbol);
		/** @brief Emits a message for the issuing native session.
		 * @param Session Active native SDK session.
		 * @param Message Borrowed UTF-8 message.
		 * @return Extension status for the log operation.
		 */
		uint32_t(UMF_EXTENSION_CALL* Log)(uint64_t Session, UMF_NativeString Message);
		/** @brief Resolves a declared object alias in an authorized scope.
		 * @param Session Active native SDK session.
		 * @param Operation Object access operation requested by the caller.
		 * @param Alias Alias published by the host contract.
		 * @param Type Type identity expected for the resolved object.
		 * @param Out Receives the object handle on success.
		 * @return Extension status for the resolution.
		 */
		uint32_t(UMF_EXTENSION_CALL* ResolveObject)(uint64_t Session, uint32_t Operation, UMF_NativeString Alias,
		                                            UMF_NativeString Type, UMF_NativeObjectHandle* Out);
		/** @brief Requests a reference operation on a native object handle.
		 * @param Session Active native SDK session.
		 * @param Operation Reference operation requested by the caller.
		 * @param Object Handle issued in the authorized object scope.
		 * @return Extension status for the reference operation.
		 */
		uint32_t(UMF_EXTENSION_CALL* Reference)(uint64_t Session, uint32_t Operation, UMF_NativeObjectHandle Object);
		/** @brief Writes the UTF-8 path of an authorized object.
		 * @param Session Active native SDK session.
		 * @param Object Object handle whose path is requested.
		 * @param Writable Set to 1 when the caller needs a writable projection.
		 * @param Buffer Caller-owned destination for the path bytes.
		 * @param Capacity Available bytes in Buffer.
		 * @param OutSize Receives the length of the path in bytes.
		 * @return Extension status for the path lookup.
		 */
		uint32_t(UMF_EXTENSION_CALL* ObjectPath)(uint64_t Session, UMF_NativeObjectHandle Object, uint32_t Writable,
		                                         char* Buffer, uint32_t Capacity, uint32_t* OutSize);
	} UMF_ExtensionHostV0;

	/** @brief Optional notification, reflection and teardown entry points.
	 * @par Lifetime
	 * The Mod keeps User state alive through Close. The host calls Close
	 * after dispatch has drained and before releasing the image.
	 */
	typedef struct UMF_ExtensionSessionV0
	{
		/// Byte size of the structure supplied by this ABI participant.
		uint32_t StructSize;
		/// ABI version returned when the World session opens.
		uint32_t Version;
		/// Mod-owned callback state passed through by the host.
		uint64_t User;
		/// Teardown callback invoked after outstanding calls drain.
		UMF_ExtensionCloseV0 Close;
		/// Optional callback invoked after the World plan is published.
		UMF_NativeWorldReadyV0 WorldReady;
		/// Optional callback serving reflection requests for the native Mod.
		UMF_NativeReflectV0 Reflect;
	} UMF_ExtensionSessionV0;

	/// Functions available before any World has been attached to the Mod.
	typedef struct UMF_GameInstanceHostV0
	{
		uint32_t StructSize;
		uint32_t Version;
		uint32_t(UMF_EXTENSION_CALL* Log)(uint64_t Session, UMF_NativeString Message);
	} UMF_GameInstanceHostV0;

	/// Registers a World session using the live GameInstance Mod state.
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_GameInstanceWorldV0)(uint64_t User, const UMF_ExtensionHostV0* Host,
	                                                              uint64_t Session, UMF_ExtensionSessionV0* Out);

	/** @brief Mod state shared by the Worlds of one GameInstance.
	 * @details Close releases Mod state after all child Worlds have closed.
	 */
	typedef struct UMF_GameInstanceSessionV0
	{
		uint32_t StructSize;
		uint32_t Version;
		uint64_t User;
		UMF_GameInstanceWorldV0 OpenWorld;
		UMF_ExtensionCloseV0 Close;
	} UMF_GameInstanceSessionV0;

	/** @brief Starts an admitted Mod and runs its load callback.
	 * @pre Call on the Game Thread.
	 * @details Return the matching version and size. The host closes a
	 * valid partial session returned on failure.
	 */
	typedef uint32_t(UMF_EXTENSION_CALL* UMF_GameInstanceEntryV0)(const UMF_GameInstanceHostV0* Host, uint64_t Session,
	                                                              UMF_GameInstanceSessionV0* Out);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif
#endif
