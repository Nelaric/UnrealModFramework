// Copyright (c) 2026 Nelaric Contributors
/** @file ModLuaRuntime.h
 * @brief Game-thread Lua state and its borrowed dispatch stack. No API
 * escapes the executor module.
 */
#pragma once
#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "ModSdkBindings.h"
#include "ModLuaApi.h"
#include "Authoring/LuaLayout.h"

/// Private adapters for the Lua executor.
namespace Mod::Lua
{
using namespace UMFLua55;

/** @brief Read a strict text argument.
 * @param Index Lua stack position.
 * @param L Current Lua state.
 * @param Limit Maximum accepted UTF-8 byte count.
 * @return A validated, bounded UTF-8 argument at Index. Raises a Lua error
 * for invalid text.
 */
FString String(lua_State* L, int Index, int32 Limit = 1024);
/** @brief Push the complete UTF-8 representation of Text.
 * @param L Current Lua state.
 * @param Text Text to encode.
 */
void Push(lua_State* L, const FString& Text);

/** @brief Fully prepared implementation. Lua registry references are scoped
 * to one interpreter.
 */
struct FImplementation
{
	/// Owned description with approved signatures and services.
	Env::FClassDesc Class;
	/// Per-file method table.
	int Prototype = LUA_NOREF;
	/// Frozen function references keyed by stage and operation.
	TMap<FString, int> Functions;
	/// Per-binding scheduling requests extracted during module evaluation.
	TMap<FString, Env::FCallbackOrder> Orders;
};

/// File execution is lazy for helpers, eager for approved entry points.
struct FModule
{
	/// Compiled function until first require.
	int Chunk = LUA_NOREF;
	/// Cached return value after execution.
	int Result = LUA_NOREF;
	/// Distinguishes active evaluation from a missing module.
	bool bLoading = false;
};

/** @brief A reference to a delegate is live only while the host holds its
 * registration.
 */
struct FDelegateRef
{
	/// Registry reference for the subscribed function.
	int Ref = LUA_NOREF;
	/// Never prolong the lifetime of a World.
	TWeakPtr<const Env::FEventSubscription> Receipt;
};

/// Per-instance references owned until Close, including async completions.
struct FReceiver
{
	/// Host-issued nonzero receiver ID.
	uint64 Id = 0;
	/// Stable while the executor is alive.
	const FImplementation* Type = nullptr;
	/// Lua self table, unique to this activation.
	int Self = LUA_NOREF;
	/// Receiver-local event functions.
	TMap<uint32, FDelegateRef> Events;
	/// Pending response callbacks by host-issued ticket.
	TMap<uint64, int> Pending;
	/// Registry entries for the callback and its original asset declaration.
	TMap<uint64, int> AssetCallbacks;
	/// Increasing subscription serial. Zero is reserved.
	uint32 LastDelegate = 0;
};

/// Synchronous stack node. Nested dispatch suspends the previous node.
struct FFrame
{
	/// Current instance and caller identity.
	FReceiver& Receiver;
	/// Valid only until Dispatch returns.
	Env::IModCallContext& Context;
	/// Host-validated incoming call.
	const Env::FCall& Call;
	/// Unique frame identity used to revoke implicit functions.
	uint64 Serial;
	/// True for channels that supply an implicit source.
	bool bSource;
	/** @brief Last successful Next result retains the argument slots for an On
	 * replacement.
	 */
	TArray<uint8> Downstream{};
};

/** @brief One isolated environment per Mod and GameInstance. Operations run
 * on the Game Thread.
 */
class FRuntime final
{
public:
	/// Close the interpreter after all receiver objects have drained.
	~FRuntime();
	/** @brief Compile the source snapshot and freeze entry points.
	 * @param Error Receives a diagnostic on failure.
	 * @param Program Borrowed, filtered program view for this Mod.
	 * @return True after all approved entries have matched actual Lua functions.
	 */
	bool Prepare(const Env::FProgramView& Program, FString& Error);
	/** @brief Create the scoped instance without host access.
	 * @param Error Receives a diagnostic on failure.
	 * @param Id Exact published identifier.
	 * @param Receiver Host-selected Lua receiver.
	 * @return True after allocating a fresh Lua self table with no game access.
	 */
	bool Create(FReceiver& Receiver, const FString& Id, FString& Error);
	/** @brief Release pending functions and self. Never invokes guest callbacks.
	 * @param Receiver Host-selected Lua receiver.
	 */
	void Release(FReceiver& Receiver);
	/** @brief Invoke one protected callback.
	 * @param Call Host operation and borrowed value projection.
	 * @param Context Host context valid only during the current callback.
	 * @param Error Receives a diagnostic on failure.
	 * @param Receiver Host-selected Lua receiver.
	 * @param Reply Receives only a complete validated reply.
	 * @param Subscription Host receipt for manual event delivery, if any.
	 * @return True for a complete reply from a live instance in the given host
	 * frame.
	 */
	bool Dispatch(FReceiver& Receiver, const Env::FCall& Call, Env::IModCallContext& Context,
	              const Env::FEventSubscription* Subscription, Env::FReply& Reply, FString& Error);
	/** @brief Look up a binding in the prepared interpreter.
	 * @param Id Exact published identifier.
	 * @return Approved class binding or null.
	 */
	const FImplementation* Find(const FString& Id) const
	{
		return Implementations.Find(Id);
	}

private:
	/// Current interpreter, allocated by Prepare.
	lua_State* L = nullptr;
	/// Read-only SDK metadata pinned by the host.
	const Env::FGameCatalog* Game = nullptr;
	/// Methods keyed by approved class ID.
	TMap<FString, FImplementation> Implementations;
	/// Modules keyed by relative file path.
	TMap<FString, FModule> Modules;
	/// Decoded channel metadata reused across deliveries.
	TMap<FString, TUniquePtr<FLayout>> Layouts;
	/// Suspended automatically on nested entry.
	FFrame* Active = nullptr;
	/// Null except while running the top level of a file.
	const FString* Loading = nullptr;
	/// Unique across nested calls and receivers in this VM.
	uint64 Serial = 0;
	/// Allocator accounting, including allocations made by the parser.
	SIZE_T Used = 0;
	/// Remaining instruction budget of the outer protected operation.
	int64 Fuel = 0;
	/// Absolute end of the shared execution window.
	double Deadline = 0;
	/// Number of nested protected calls.
	int Depth = 0;
	/// Sticky limit failure, never reset by a Lua exception.
	const TCHAR* Fault = nullptr;
	/** @brief Recover the interpreter owner.
	 * @param State Interpreter with a live execution budget.
	 * @return Interpreter state associated with L.
	 */
	static FRuntime& Get(lua_State* State);
	/** @brief Resize a VM-owned block within the shared budget.
	 * @param Data Allocation to resize, or null for a new block.
	 * @param Old Existing allocation size when Data is non-null.
	 * @param Size Requested bytes, zero to free.
	 * @param User Owning execution environment.
	 * @return A resized allocation, or null on budget exhaustion.
	 */
	static void* Allocate(void* User, void* Data, size_t Old, size_t Size);
	/** @brief Account for a block of VM instructions, including reentrant
	 * dispatch.
	 * @param State Interpreter with a live execution budget.
	 */
	static void Count(lua_State* State, lua_Debug*);
	/** @brief Charge for instructions and native loop iterations.
	 * @param Work Estimated cost. Negative values signal overflow.
	 */
	void Charge(int64 Work);
	/** @brief Protect marshalling and execution together.
	 * @param Body Operation to run under a protected call.
	 * @param Error Receives a diagnostic on failure.
	 * @return Success only when the protected operation finished within the
	 * shared limits.
	 */
	bool Run(TFunctionRef<void()> Body, FString& Error);
	/// Install only the allowed Lua and game functions.
	void Open();
	/** @brief Load once in a private environment and leave its value on the stack.
	 * @param File Canonical executor-relative source path.
	 */
	void Load(const FString& File);
	/** @brief Match declared methods and service implementations with the actual
	 * module.
	 * @param Impl Approved Lua implementation being prepared.
	 */
	void Bind(FImplementation& Impl);
	/** @brief Require authorized dispatch.
	 * @return Current live frame or raise a Lua error.
	 */
	FFrame& Frame();
	/** @brief Resolve a fixed channel layout.
	 * @param Id Exact published identifier.
	 * @return Channel layout derived from the host catalog.
	 */
	const FLayout& Layout(const FString& Id);
	/** @brief Push the value at the cursor, consuming exactly its projected width.
	 * @param Bytes Borrowed input bytes consumed in declaration order.
	 * @param Type Declared wire type.
	 * @param Types Value schema for nested records and enums.
	 */
	void Decode(const FString& Type, TConstArrayView<uint8>& Bytes, const Env::FServiceDesc& Types);
	/** @brief Append a validated argument, resolving opaque objects from this
	 * receiver only.
	 * @param Index Lua stack position.
	 * @param Out Destination for the projected field.
	 * @param Type Declared wire type.
	 * @param Types Value schema for nested records and enums.
	 */
	void Encode(const FString& Type, int Index, Env::FArguments& Out, const Env::FServiceDesc& Types);
	/** @brief Push a token-bearing object proxy bound to the current receiver.
	 * @param Token Receiver-scoped object token.
	 * @param Type Declared wire type.
	 * @param bSource Bind the active source instead of an object token.
	 */
	void Object(uint64 Token, const FString& Type, bool bSource = false);
	/** @brief Validate a game object proxy.
	 * @param Index Lua stack position.
	 * @return The type and receiver-checked target supplied by an explicit proxy.
	 */
	uint64 Token(int Index);
	/** @brief Forward a projected request to ModEnv.
	 * @param Call Host operation and borrowed value projection.
	 * @return An outgoing request's validated reply, raising a Lua error on
	 * denial.
	 */
	Env::FReply Invoke(const Env::FCall& Call);
	/** @brief Invoke the method captured by a lookup.
	 * @return The results of a current or explicit SDK method.
	 */
	int Method();
	/** @brief Resolve a method for an object or the active source.
	 * @return A matching SDK method closure for the specified lookup.
	 */
	int Lookup();
	/** @brief Dispatch a framework helper.
	 * @return Results for a public Mod helper.
	 */
	int Library();
	/** @brief Create a typed asset descriptor without invoking the host.
	 * @param Kind Name of the Lua constructor.
	 * @return One immutable descriptor on the stack.
	 */
	int AssetReference(const FString& Kind);
	/** @brief Handle one descriptor or asset view method.
	 * @return Number of results on the Lua stack.
	 */
	int AssetMethod();
	/** @brief Marshal a reference in an active receiver frame.
	 * @param Index Descriptor or loaded view.
	 * @param Operation Versioned asset operation name.
	 * @param Ticket Existing lease or cancellation ticket.
	 * @return Host token, boolean or request ID.
	 */
	uint64 AssetRequest(int Index, const FString& Operation, uint64 Ticket = 0);
	/** @brief Push a view of an engine asset, or nil for a missing target.
	 * @param Index Descriptor with type and path.
	 * @param Id Receiver-local asset token.
	 * @param bRetained True for an explicit load.
	 */
	void AssetView(int Index, uint64 Id, bool bRetained);
	/// Consume a previously submitted asynchronous request exactly once.
	void DeliverAsset();
	/** @brief Cancel a pending asset request for the current receiver.
	 * @return One boolean result.
	 */
	int CancelAsset();
	/** @brief Manage a receiver-local event subscription.
	 * @param Remove True to unsubscribe an existing delegate.
	 * @return Subscription handle or removal acknowledgement.
	 */
	int Subscribe(bool Remove);
	/** @brief Resolve or withdraw a service or cancel a request.
	 * @return Service call results or a single request ticket.
	 */
	int Service();
	/** @brief Invoke a method on a pinned service registration.
	 * @return Immediate service result or an async ticket on a bound proxy.
	 */
	int CallService();
	/** @brief Complete one asynchronous invocation.
	 * @return Zero once the provider's single-use completion has been accepted.
	 */
	int Respond();
	/** @brief Deliver a service invocation or its terminal result.
	 * @param Reply Receives only a complete validated reply.
	 */
	void DeliverService(Env::FReply& Reply);
	/** @brief Continue an On Hook exactly once.
	 * @return Downstream projected values for the active wrapping call.
	 */
	int Next();
	/** @brief Decode a channel and translate the Lua return count into a
	 * framework action.
	 * @param Reply Receives only a complete validated reply.
	 * @param Subscription Host receipt for manual event delivery, if any.
	 */
	void Channel(const Env::FEventSubscription* Subscription, Env::FReply& Reply);
	/** @brief Serialize a Hook decision.
	 * @param Count Number of supplied Lua result values.
	 * @param Result True to replace the result slot.
	 * @param Shape Channel layout of the active Hook.
	 * @param Start Lua index of the first supplied value.
	 * @return A complete projected replacement using the untouched slots of the
	 * input.
	 */
	TArray<uint8> Replacement(const FLayout& Shape, int Start, int Count, bool Result);
	/** @brief Resolve an approved method in the Lua registry.
	 * @return The function implementing this exact operation, signature and
	 * stage.
	 */
	int Callback() const;
};
} // namespace Mod::Lua
