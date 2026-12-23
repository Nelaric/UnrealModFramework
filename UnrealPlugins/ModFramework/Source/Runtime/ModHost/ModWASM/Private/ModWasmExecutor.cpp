// Copyright (c) 2026 Nelaric Contributors
// One Wasmtime store per prepared program. No engine objects escape this module.
#include "ModWasmExecutor.h"

#include "ModWasmProgram.h"
#include "Misc/ScopeExit.h"
#include <initializer_list>

#if UMF_WITH_WASMTIME
THIRD_PARTY_INCLUDES_START
#if PLATFORM_WINDOWS
#define WASM_API_EXTERN
#define WASI_API_EXTERN
#endif
#include <wasmtime.h>
THIRD_PARTY_INCLUDES_END
#if !defined(WASMTIME_FEATURE_PULLEY) || !defined(WASMTIME_FEATURE_CRANELIFT)
#error "ModWASM requires the Wasmtime C API with both Pulley and Cranelift enabled."
#endif
#endif

namespace Mod::Wasm
{
namespace
{
#if UMF_WITH_WASMTIME
static_assert(sizeof(void*) == 8 && PLATFORM_LITTLE_ENDIAN, "Pulley64 requires a 64-bit little-endian host.");
constexpr int64 MaxMemoryBytes = int64(MaxPages) * 65536;
constexpr uint64 InitializationFuel = 20000000;
constexpr uint64 DispatchFuel = 5000000;
constexpr uint32 MaxHostCalls = 1024;
constexpr uint32 TransferBudget = 8 * Protocol::MaxBytes;

bool DecodeName(const wasm_name_t* Name, FString& Out)
{
	return Name && ReadName(reinterpret_cast<const uint8*>(Name->data), Name->size, Out);
}

// All protocol functions have exactly one i32 result. Reject references,
// imported storage and alternate signatures before creating any guest instance.
bool HasType(const wasm_externtype_t* Type, const char* Parameters)
{
	if (wasm_externtype_kind(Type) != WASM_EXTERN_FUNC)
	{
		return false;
	}
	const auto* Function = wasm_externtype_as_functype_const(Type);
	if (!Function)
	{
		return false;
	}
	const auto* Input = wasm_functype_params(Function);
	const auto* Output = wasm_functype_results(Function);
	if (Input->size != static_cast<SIZE_T>(FCStringAnsi::Strlen(Parameters)) || Output->size != 1 ||
	    wasm_valtype_kind(Output->data[0]) != WASM_I32)
	{
		return false;
	}
	for (SIZE_T Index = 0; Index < Input->size; ++Index)
	{
		if (wasm_valtype_kind(Input->data[Index]) != (Parameters[Index] == 'l' ? WASM_I64 : WASM_I32))
		{
			return false;
		}
	}
	return true;
}

wasmtime_val_t I32(uint32 Value)
{
	wasmtime_val_t Result{};
	Result.kind = WASMTIME_I32;
	Result.of.i32 = static_cast<int32>(Value);
	return Result;
}

wasmtime_val_t I64(uint64 Value)
{
	wasmtime_val_t Result{};
	Result.kind = WASMTIME_I64;
	Result.of.i64 = static_cast<int64>(Value);
	return Result;
}

/// Borrowed only for the engine call. No linear memory address is stored.
struct FFrame
{
	Env::IModCallContext& Context;
	const Env::FCall& Call;
	uint64 InstanceId;
	bool bContinued = false;
};

struct FSubscription
{
	Env::FEventRequest Request;
	/** @brief A persistent guest cannot retain a discarded or closed World's
	 * registration.
	 */
	TWeakPtr<const Env::FEventSubscription> Receipt;
};

/** @brief Holds the instance, its checked functions and all copied binding
 * metadata. C owns the call stack; nested
 * entry temporarily suspends the
 * previous frame.
 */
class FRuntime
{
public:
	~FRuntime()
	{
		Close();
	}

	bool Prepare(const Env::FProgramView& Program, FString& Error);
	bool GetCallbackOrder(const FString& ClassId, const Env::FCallbackDesc& Binding, Env::FCallbackOrder& Out) const;
	bool Create(const Env::FClassDesc& Class, uint64 InstanceId, FString& Error);
	bool Dispatch(uint64 InstanceId, const Env::FCall& Call, Env::IModCallContext& Context,
	              const Env::FEventSubscription* Event, Env::FReply& Reply, FString& Error);
	void Destroy(uint64 InstanceId);
	void Close();

private:
	bool Link(const Env::FProgramView& Program, FString& Error);
	bool ReadDescription(TConstArrayView<Env::FClassDesc> Classes, FString& Error);
	bool Budget(uint64 Amount, FString& Error);
	bool Run(const FString& Name, std::initializer_list<wasmtime_val_t> Args, int32& Result, FString& Error);
	bool Command(const FString& Name, std::initializer_list<wasmtime_val_t> Args, FString& Error);
	bool Buffer(uint32 Size, uint32& Offset, FString& Error);
	bool Range(uint32 Offset, uint32 Size) const;
	bool EngineResult(wasmtime_error_t* Failure, wasm_trap_t* Trap, FString& Error);
	bool Fault(const FString& Message, FString& Error);
	bool Import(bool bNext, const wasmtime_val_t* Arguments, int32& Written, FString& Error);

	template <bool bNext>
	static wasm_trap_t* HostCall(void* Data, wasmtime_caller_t* Caller, const wasmtime_val_t* Args, size_t Count,
	                             wasmtime_val_t* Results, size_t ResultCount);

	wasm_engine_t* Engine = nullptr;
	wasmtime_module_t* Module = nullptr;
	wasmtime_store_t* Store = nullptr;
	wasmtime_context_t* Current = nullptr;
	wasmtime_memory_t Memory{};
	TMap<FString, wasmtime_func_t> Functions;
	FProgram Description;
	TMap<uint64, const FImplementation*> Instances;
	TMap<uint64, TMap<uint32, FSubscription>> Subscriptions;
	FFrame* Active = nullptr;
	uint32 Depth = 0;
	uint32 Calls = 0;
	uint32 BytesLeft = 0;
	bool bReady = false;
	bool bFaulted = false;
};

bool FRuntime::Fault(const FString& Message, FString& Error)
{
	bFaulted = true;
	Error = Message;
	return false;
}

bool FRuntime::EngineResult(wasmtime_error_t* Failure, wasm_trap_t* Trap, FString& Error)
{
	if (!Failure && !Trap)
	{
		return true;
	}
	wasm_byte_vec_t Message{};
	if (Failure)
	{
		wasmtime_error_message(Failure, &Message);
		wasmtime_error_delete(Failure);
	}
	else
	{
		wasm_trap_message(Trap, &Message);
	}
	if (Trap)
	{
		wasm_trap_delete(Trap);
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Message.data),
	                        static_cast<int32>(FMath::Min<SIZE_T>(Message.size, 4096)));
	Error = FString(TEXT("ModWASM: ")) + FString(Text.Length(), Text.Get());
	wasm_byte_vec_delete(&Message);
	bFaulted = true;
	return false;
}

bool FRuntime::Budget(uint64 Amount, FString& Error)
{
	if (!Current || bFaulted)
	{
		Error = TEXT("The WASM store is closed or faulted.");
		return false;
	}
	// Nested dispatch must spend the remaining outer allowance.
	if (Depth)
	{
		return true;
	}
	Calls = 0;
	BytesLeft = TransferBudget;
	return EngineResult(wasmtime_context_set_fuel(Current, Amount), nullptr, Error);
}

bool FRuntime::Run(const FString& Name, std::initializer_list<wasmtime_val_t> Args, int32& Result, FString& Error)
{
	Result = -1;
	const auto* Function = Functions.Find(Name);
	if (!Function || !Current || bFaulted)
	{
		return Fault(TEXT("WASM export unavailable: ") + Name, Error);
	}
	wasm_trap_t* Trap = nullptr;
	wasmtime_val_t Value{};
	auto* Failure = wasmtime_func_call(Current, Function, Args.begin(), Args.size(), &Value, 1, &Trap);
	if (!EngineResult(Failure, Trap, Error))
	{
		Error = Name + TEXT(": ") + Error;
		return false;
	}
	if (bFaulted || Value.kind != WASMTIME_I32)
	{
		return Fault(TEXT("Invalid result or nested fault in ") + Name, Error);
	}
	Result = Value.of.i32;
	return true;
}

bool FRuntime::Command(const FString& Name, std::initializer_list<wasmtime_val_t> Args, FString& Error)
{
	int32 Status;
	return Run(Name, Args, Status, Error) && (!Status || Fault(TEXT("WASM command failed: ") + Name, Error));
}

bool FRuntime::Range(uint32 Offset, uint32 Size) const
{
	const SIZE_T Total = wasmtime_memory_data_size(Current, &Memory);
	return Size <= Protocol::MaxBytes && Offset <= Total && Size <= Total - Offset;
}

bool FRuntime::Buffer(uint32 Size, uint32& Offset, FString& Error)
{
	int32 Address;
	if (!Run(UTF8_TO_TCHAR(Protocol::Buffer.Name), {I32(Depth), I32(Size)}, Address, Error))
	{
		return false;
	}
	Offset = static_cast<uint32>(Address);
	return (Address > 0 && Range(Offset, Size)) || Fault(TEXT("Invalid WASM transfer buffer."), Error);
}

bool FRuntime::Link(const Env::FProgramView& Program, FString& Error)
{
	wasm_importtype_vec_t Imports{};
	wasm_exporttype_vec_t Exports{};
	wasmtime_module_imports(Module, &Imports);
	wasmtime_module_exports(Module, &Exports);
	ON_SCOPE_EXIT
	{
		wasm_importtype_vec_delete(&Imports);
		wasm_exporttype_vec_delete(&Exports);
	};

	TArray<wasmtime_extern_t> HostFunctions;
	TSet<FString> Imported;
	for (SIZE_T Index = 0; Index < Imports.size; ++Index)
	{
		const auto* Import = Imports.data[Index];
		const auto* Type = wasm_importtype_type(Import);
		FString Namespace, Name;
		if (!DecodeName(wasm_importtype_module(Import), Namespace) ||
		    !Namespace.Equals(UTF8_TO_TCHAR(Protocol::Module), ESearchCase::CaseSensitive) ||
		    !DecodeName(wasm_importtype_name(Import), Name) || Imported.Contains(Name))
		{
			return Fault(TEXT("Unknown or duplicate WASM import. WASI and imported storage are disabled."), Error);
		}
		const bool bNext = Name.Equals(UTF8_TO_TCHAR(Protocol::Next.Name), ESearchCase::CaseSensitive);
		if ((!bNext && !Name.Equals(UTF8_TO_TCHAR(Protocol::Invoke.Name), ESearchCase::CaseSensitive)) ||
		    !HasType(Type, bNext ? Protocol::Next.Parameters : Protocol::Invoke.Parameters))
		{
			return Fault(TEXT("Invalid WASM import or signature: ") + Name, Error);
		}
		Imported.Add(Name);
		wasmtime_extern_t Function{};
		Function.kind = WASMTIME_EXTERN_FUNC;
		wasmtime_func_new(Current, wasm_externtype_as_functype_const(Type), bNext ? &HostCall<true> : &HostCall<false>,
		                  this, nullptr, &Function.of.func);
		HostFunctions.Add(Function);
	}

	TMap<FString, TPair<FString, const char*>> Expected;
	for (const auto& Function : Protocol::Exports)
	{
		const FString Name = UTF8_TO_TCHAR(Function.Name);
		Expected.Emplace(Name, TPair<FString, const char*>(Name, Function.Parameters));
	}
	for (const auto& Class : Program.Classes)
	{
		const FString Prefix = UTF8_TO_TCHAR(Protocol::FactoryPrefix);
		if (!Class.Entry.StartsWith(Prefix, ESearchCase::CaseSensitive) || Class.Entry.Len() <= Prefix.Len() ||
		    Expected.Contains(Class.Entry))
		{
			return Fault(TEXT("Duplicate or invalid WASM creation entry: ") + Class.Entry, Error);
		}
		Expected.Emplace(Class.Entry, TPair<FString, const char*>(Class.Entry, "l"));
	}
	bool bMemory = false;
	for (SIZE_T Index = 0; Index < Exports.size; ++Index)
	{
		const auto* Export = Exports.data[Index];
		const auto* Type = wasm_exporttype_type(Export);
		FString Name;
		if (!DecodeName(wasm_exporttype_name(Export), Name))
		{
			return Fault(TEXT("Invalid WASM export name."), Error);
		}
		if (!bMemory && Name.Equals(TEXT("memory"), ESearchCase::CaseSensitive) &&
		    wasm_externtype_kind(Type) == WASM_EXTERN_MEMORY)
		{
			bMemory = true;
			continue;
		}
		const auto* Signature = Expected.Find(Name);
		if (!Signature || !Signature->Key.Equals(Name, ESearchCase::CaseSensitive) || !HasType(Type, Signature->Value))
		{
			return Fault(TEXT("Unapproved WASM export or signature: ") + Name, Error);
		}
		Expected.Remove(Name);
		Functions.Add(Name, wasmtime_func_t{});
	}
	if (!Expected.IsEmpty() || !bMemory)
	{
		return Fault(TEXT("Missing WASM memory, lifecycle function or class factory."), Error);
	}

	wasmtime_instance_t Instance{};
	wasm_trap_t* Trap = nullptr;
	auto* Failure =
	    wasmtime_instance_new(Current, Module, HostFunctions.GetData(), HostFunctions.Num(), &Instance, &Trap);
	if (!EngineResult(Failure, Trap, Error))
	{
		return false;
	}
	wasmtime_extern_t Value{};
	if (!wasmtime_instance_export_get(Current, &Instance, "memory", 6, &Value))
	{
		return Fault(TEXT("Cannot bind WASM memory."), Error);
	}
	Memory = Value.of.memory;
	wasmtime_extern_delete(&Value);
	for (auto& [Name, Function] : Functions)
	{
		const FTCHARToUTF8 Bytes(*Name);
		if (!wasmtime_instance_export_get(Current, &Instance, Bytes.Get(), Bytes.Length(), &Value))
		{
			return Fault(TEXT("Cannot bind WASM function: ") + Name, Error);
		}
		Function = Value.of.func;
		wasmtime_extern_delete(&Value);
	}
	return true;
}

bool FRuntime::ReadDescription(TConstArrayView<Env::FClassDesc> Classes, FString& Error)
{
	int32 Version;
	if (!Run(UTF8_TO_TCHAR(Protocol::Init.Name), {}, Version, Error))
	{
		return false;
	}
	if (Version != static_cast<int32>(Protocol::Version))
	{
		return Fault(TEXT("WASM initialization failed or ABI version mismatch."), Error);
	}
	uint32 Offset;
	int32 Size = 0;
	if (!Buffer(Protocol::MaxBytes, Offset, Error) ||
	    !Run(UTF8_TO_TCHAR(Protocol::Describe.Name), {I32(Offset), I32(Protocol::MaxBytes)}, Size, Error))
	{
		return false;
	}
	if (Size <= 0 || !Range(Offset, static_cast<uint32>(Size)))
	{
		return Fault(TEXT("WASM description lies outside linear memory."), Error);
	}
	// Decode owns its results. No engine function runs while this view exists.
	return Description.Decode({wasmtime_memory_data(Current, &Memory) + Offset, Size}, Classes, Error);
}

bool FRuntime::Prepare(const Env::FProgramView& Program, FString& Error)
{
	if (Engine)
	{
		Error = TEXT("WASM engine is already initialized.");
		return false;
	}
	// Revalidate on activation. Admission and store creation can occur in different sessions.
	if (!ValidateProgram(Program, Error))
	{
		return false;
	}
	const auto Code = Program.FindFile(TEXT("Main.wasm"));
	auto* Config = wasm_config_new();
	if (!Config)
	{
		return Fault(TEXT("Cannot allocate the Wasmtime configuration."), Error);
	}
	// Cranelift translates the admitted wasm32 module to interpreted Pulley bytecode on every host.
	wasmtime_config_strategy_set(Config, WASMTIME_STRATEGY_CRANELIFT);
	if (!EngineResult(wasmtime_config_target_set(Config, "pulley64"), nullptr, Error))
	{
		wasm_config_delete(Config);
		Error = TEXT("Cannot select Wasmtime target 'pulley64': ") + Error;
		return false;
	}
	wasmtime_config_signals_based_traps_set(Config, false);
	// Avoid the default 4 GiB address-space reservation per memory on 64-bit hosts.
	wasmtime_config_memory_reservation_set(Config, MaxMemoryBytes);
	wasmtime_config_memory_reservation_for_growth_set(Config, 0);
	wasmtime_config_consume_fuel_set(Config, true);
	wasmtime_config_max_wasm_stack_set(Config, 256 * 1024);
	wasmtime_config_wasm_memory64_set(Config, false);
	wasmtime_config_wasm_multi_memory_set(Config, false);
#ifdef WASMTIME_FEATURE_THREADS
	wasmtime_config_wasm_threads_set(Config, false);
#endif
	Engine = wasm_engine_new_with_config(Config); // Takes ownership of Config.
	if (!Engine)
	{
		return Fault(TEXT("Cannot create the Wasmtime Pulley64 engine."), Error);
	}
	if (!wasmtime_engine_is_pulley(Engine))
	{
		return Fault(TEXT("ModWASM requires Pulley64. Refusing to compile with a native Wasmtime engine."), Error);
	}
	// Deliberately use the standard binary compiler, never deserialize/AOT input.
	if (!EngineResult(wasmtime_module_new(Engine, Code.GetData(), Code.Num(), &Module), nullptr, Error))
	{
		return false;
	}
	Store = wasmtime_store_new(Engine, nullptr, nullptr);
	if (!Store)
	{
		return Fault(TEXT("Cannot create a WASM store."), Error);
	}
	wasmtime_store_limiter(Store, MaxMemoryBytes, MaxElements, 1, 1, 1);
	Current = wasmtime_store_context(Store);
	// Active stays null throughout instantiation, explicit initialization and
	// metadata extraction. An attempted game import at any of these steps traps.
	if (!Budget(InitializationFuel, Error) || !Link(Program, Error) || !ReadDescription(Program.Classes, Error))
	{
		return false;
	}
	bReady = true;
	Error.Reset();
	return true;
}

bool FRuntime::GetCallbackOrder(const FString& ClassId, const Env::FCallbackDesc& Binding,
                                Env::FCallbackOrder& Out) const
{
	const auto* Implementation = Description.Implementations.FindByPredicate(
	    [&](const FImplementation& Item) { return Item.Class.ClassId.Equals(ClassId, ESearchCase::CaseSensitive); });
	if (!bReady || !Implementation)
	{
		return false;
	}
	// Guest indices drive dispatch and can differ from the approved declaration order.
	const auto* Callback = Implementation->Callbacks.FindByPredicate([&](const FCallback& Item)
	                                                                 { return Matches(Item.Binding, Binding); });
	if (!Callback)
	{
		return false;
	}
	Out = {Callback->Priority, Callback->Before, Callback->After};
	return true;
}

bool FRuntime::Create(const Env::FClassDesc& Class, uint64 InstanceId, FString& Error)
{
	const FImplementation* Implementation = Description.Implementations.FindByPredicate(
	    [&](const FImplementation& Candidate)
	    {
		    const auto& Approved = Candidate.Class;
		    return Approved.ClassId.Equals(Class.ClassId, ESearchCase::CaseSensitive) &&
		           Approved.Entry.Equals(Class.Entry, ESearchCase::CaseSensitive) &&
		           Approved.ParentTypeId.Equals(Class.ParentTypeId, ESearchCase::CaseSensitive) &&
		           Approved.ExecutorId == Class.ExecutorId && Approved.Scope == Class.Scope &&
		           Approved.Callbacks.Num() == Class.Callbacks.Num();
	    });
	if (!bReady || Active || !InstanceId || Instances.Contains(InstanceId) || !Implementation ||
	    Instances.Num() >= 4096)
	{
		Error = TEXT("WASM instance identity or declaration is invalid: ") + Class.ClassId;
		return false;
	}
	for (int32 I = 0; I < Class.Callbacks.Num(); ++I)
	{
		if (!Matches(Class.Callbacks[I], Implementation->Class.Callbacks[I]))
		{
			Error = TEXT("WASM callback changed after preparation: ") + Class.ClassId;
			return false;
		}
	}
	if (!Budget(DispatchFuel, Error) || !Command(Class.Entry, {I64(InstanceId)}, Error))
	{
		return false;
	}
	Instances.Add(InstanceId, Implementation);
	Error.Reset();
	return true;
}

void FRuntime::Destroy(uint64 InstanceId)
{
	if (!Instances.Remove(InstanceId))
	{
		return;
	}
	Subscriptions.Remove(InstanceId);
	if (Active || Depth)
	{
		bFaulted = true;
		return;
	}
	FString Error;
	if (bReady && !bFaulted &&
	    (!Budget(DispatchFuel, Error) || !Command(UTF8_TO_TCHAR(Protocol::Destroy.Name), {I64(InstanceId)}, Error)))
	{
		UE_LOG(LogTemp, Warning, TEXT("WASM instance teardown: %s"), *Error);
	}
}

void FRuntime::Close()
{
	if (bReady && !bFaulted && Instances.IsEmpty() && !Depth)
	{
		FString Error;
		if (!Budget(DispatchFuel, Error) || !Command(UTF8_TO_TCHAR(Protocol::Shutdown.Name), {}, Error))
		{
			UE_LOG(LogTemp, Warning, TEXT("WASM shutdown: %s"), *Error);
		}
	}
	// Host resources never depend on guest destructors or a working allocator.
	bReady = false;
	Active = nullptr;
	Current = nullptr;
	Instances.Reset();
	Subscriptions.Reset();
	Functions.Reset();
	Description = {};
	if (Store)
	{
		wasmtime_store_delete(Store);
		Store = nullptr;
	}
	if (Module)
	{
		wasmtime_module_delete(Module);
		Module = nullptr;
	}
	if (Engine)
	{
		wasm_engine_delete(Engine);
		Engine = nullptr;
	}
}

/** @brief The input copy belongs to the host. Length prefixes are decoded
 * without alignment assumptions. A null
 * handle is just a number, never an
 * address.
 */
struct FArguments
{
	TConstArrayView<uint8> Bytes;

	bool Skip(uint32 Count)
	{
		if (Count > static_cast<uint32>(Bytes.Num()))
		{
			return false;
		}
		Bytes = Bytes.RightChop(static_cast<int32>(Count));
		return true;
	}

	bool Word(uint32& Value)
	{
		if (Bytes.Num() < 4)
		{
			return false;
		}
		Value = uint32(Bytes[0]) | uint32(Bytes[1]) << 8 | uint32(Bytes[2]) << 16 | uint32(Bytes[3]) << 24;
		return Skip(4);
	}

	bool String(FString& Value, bool bAllowEmpty = false)
	{
		uint32 Size;
		return Word(Size) && Size <= static_cast<uint32>(Bytes.Num()) &&
		       ((bAllowEmpty && !Size) || ReadName(Bytes.GetData(), Size, Value)) && Skip(Size);
	}

	bool Projected(const FString& Shape)
	{
		for (int32 Field = 0; Field < Shape.Len() - 1; ++Field)
		{
			const TCHAR Code = Shape[Field];
			if (Code == TEXT('s'))
			{
				FString Value;
				if (!String(Value, true))
				{
					return false;
				}
			}
			else if (Code == TEXT('b'))
			{
				if (Bytes.IsEmpty() || Bytes[0] > 1 || !Skip(1))
				{
					return false;
				}
			}
			else if (!Skip(Code == TEXT('o') ? 8u : uint32(Code - TEXT('0'))))
			{
				return false;
			}
		}
		return Bytes.IsEmpty();
	}
};

bool CheckResult(TCHAR Type, TConstArrayView<uint8> Bytes)
{
	switch (Type)
	{
	case TEXT('v'):
		return Bytes.IsEmpty();
	case TEXT('o'):
		return Bytes.Num() == 8;
	case TEXT('b'):
		return Bytes.Num() == 1 && Bytes[0] <= 1;
	default:
		return Bytes.Num() == Type - TEXT('0');
	}
}

template <bool bNext>
wasm_trap_t* FRuntime::HostCall(void* Data, wasmtime_caller_t* Caller, const wasmtime_val_t* Args, size_t Count,
                                wasmtime_val_t* Results, size_t ResultCount)
{
	auto& Runtime = *static_cast<FRuntime*>(Data);
	// A reentrant Wasmtime call must use the context lent by this caller.
	TGuardValue<wasmtime_context_t*> Guard(Runtime.Current, wasmtime_caller_context(Caller));
	FString Error;
	int32 Written = -1;
	if (Count != (bNext ? 4u : 5u) || ResultCount != 1 || !Runtime.Import(bNext, Args, Written, Error))
	{
		Runtime.bFaulted = true;
		if (Error.IsEmpty())
		{
			Error = TEXT("Invalid WASM import arguments or inactive callback frame.");
		}
		const FTCHARToUTF8 Message(*Error);
		return wasmtime_trap_new(Message.Get(), Message.Length());
	}
	Results[0] = I32(static_cast<uint32>(Written));
	return nullptr;
}

bool FRuntime::Import(bool bNext, const wasmtime_val_t* Arguments, int32& Written, FString& Error)
{
	if (!bReady || bFaulted || !Active || ++Calls > MaxHostCalls)
	{
		Error = TEXT("WASM host call outside dispatch or over budget.");
		return false;
	}
	auto& Frame = *Active;
	const uint32 Slot = bNext ? 0 : static_cast<uint32>((Arguments++)->of.i32);
	const uint32 Offset = static_cast<uint32>(Arguments[0].of.i32);
	const uint32 Size = static_cast<uint32>(Arguments[1].of.i32);
	const uint32 Destination = static_cast<uint32>(Arguments[2].of.i32);
	const uint32 Capacity = static_cast<uint32>(Arguments[3].of.i32);
	if (!Range(Offset, Size) || !Range(Destination, Capacity) || Size > BytesLeft)
	{
		Error = TEXT("WASM import range or transfer budget exceeded.");
		return false;
	}
	BytesLeft -= Size;
	TArray<uint8> Copy;
	if (Size)
	{
		Copy.Append(wasmtime_memory_data(Current, &Memory) + Offset, static_cast<int32>(Size));
	}
	Env::FCall Request;
	Env::FServiceMessage Service;
	Request.Input = Copy;
	FArguments ArgumentsView{Copy};
	TCHAR ResultType = TEXT('v');
	FSubscription Subscription;
	uint32 Token = 0;
	bool bSubscribe = false;
	bool bUnsubscribe = false;
	if (bNext)
	{
		if (Frame.bContinued || !Frame.Call.Stage.Equals(TEXT("On"), ESearchCase::CaseSensitive) ||
		    Size != static_cast<uint32>(Frame.Call.Input.Num()) || Capacity < Size)
		{
			Error = TEXT("Next requires an unused On continuation with the current projection.");
			return false;
		}
		// The guest cannot supply a different channel, signature or caller.
		Request.OperationId = Frame.Call.OperationId;
		Request.SignatureId = Frame.Call.SignatureId;
		Request.Stage = Frame.Call.Stage;
		Frame.bContinued = true;
	}
	else if (Slot == Protocol::AssetCall)
	{
		Request.Stage = TEXT("SDK");
		Request.OperationId = TEXT("Asset");
		Request.SignatureId = TEXT("umf.asset.v1");
		ResultType = TEXT('o');
	}
	else if (Slot < Protocol::ServiceCount)
	{
		Request.Stage = TEXT("SDK");
		Request.OperationId = UTF8_TO_TCHAR(Protocol::Services[Slot]);
		Request.SignatureId = UTF8_TO_TCHAR(Protocol::ServiceSignature);
		FString Text;
		switch (Slot)
		{
		case 0:
			if (!ArgumentsView.String(Text, true))
			{
				return false;
			}
			// The host receives UTF-8 text. The wasm32 length word is private to the import.
			Request.Input = Request.Input.RightChop(sizeof(uint32));
			break;
		case 1: // Object, class, creation and player lookup by authorized alias.
		case 2:
		case 3:
		case 4:
			if (!ArgumentsView.String(Text) || !ArgumentsView.String(Text))
			{
				return false;
			}
			ResultType = TEXT('o');
			break;
		case 5:
		case 6:
		case 7:
			if (!ArgumentsView.Skip(8))
			{
				return false;
			}
			ResultType = Slot == 5 ? TEXT('b') : TEXT('v');
			break;
		case 8:
		case 9:
		{
			bSubscribe = Slot == 8;
			bUnsubscribe = !bSubscribe;
			if (!ArgumentsView.Word(Token) || !Token || Token > 0x7fffffffu)
			{
				return false;
			}
			auto* Bound = Subscriptions.Find(Frame.InstanceId);
			const auto* Existing = Bound ? Bound->Find(Token) : nullptr;
			const bool bLive = Existing && Existing->Receipt.IsValid();
			if (bUnsubscribe != bLive)
			{
				return false;
			}
			if (bSubscribe && Bound && Bound->Num() >= 4096)
			{
				// World shutdown and failed channel publication do not issue a guest Unsubscribe.
				for (auto It = Bound->CreateIterator(); It; ++It)
				{
					if (!It.Value().Receipt.IsValid())
					{
						It.RemoveCurrent();
					}
				}
			}
			auto& Event = Subscription.Request;
			Event.DelegateId = Token;
			if (bSubscribe && ((Bound && Bound->Num() >= 4096) || !ArgumentsView.String(Event.OperationId) ||
			                   !ArgumentsView.String(Event.SignatureId) || !ArgumentsView.Word(Event.Width) ||
			                   !Event.Width || Event.Width >= Protocol::MaxBytes))
			{
				return false;
			}
			Request.Event = &Event;
			Request.Input = {};
			break;
		}
		case 10: // ServiceCall. The host owns operation lookup, authorization and value validation.
		{
			uint32 Op, Low, High;
			if (!ArgumentsView.Word(Op) || Op > uint32(Env::EServiceOperation::Acquire) || !ArgumentsView.Word(Low) ||
			    !ArgumentsView.Word(High) || !ArgumentsView.String(Request.OperationId) ||
			    !ArgumentsView.String(Service.Method, true) || !ArgumentsView.String(Request.SignatureId))
			{
				return false;
			}
			Service.Operation = static_cast<Env::EServiceOperation>(Op);
			// The v1 command identity is a registration for Invoke and a request for terminal commands.
			const uint64 Identity = uint64(Low) | (uint64(High) << 32);
			if (Service.Operation == Env::EServiceOperation::Invoke)
			{
				Service.Target.Value = Identity;
			}
			else
			{
				Service.Ticket = Identity;
			}
			Request.Stage = TEXT("Service");
			Request.Service = &Service;
			Request.Input = ArgumentsView.Bytes;
			ArgumentsView.Bytes = {};
			break;
		}
		default:
			return false;
		}
		if (!ArgumentsView.Bytes.IsEmpty())
		{
			return false;
		}
	}
	else
	{
		const uint32 Index = Slot - Protocol::ServiceCount;
		if (Index >= static_cast<uint32>(Description.APIs.Num()))
		{
			Error = TEXT("Unknown WASM API slot.");
			return false;
		}
		const auto& API = Description.APIs[Index];
		if (!ArgumentsView.Projected(API.Shape))
		{
			Error = TEXT("Malformed WASM API arguments: ") + API.Id;
			return false;
		}
		Request.Stage = TEXT("API");
		Request.OperationId = API.Id;
		Request.SignatureId = API.Signature;
		ResultType = API.Shape[API.Shape.Len() - 1];
	}

	Env::FReply Result;
	// Neither a guest pointer nor a pointer into a mutable registration map
	// may survive the call. The host may grow memory or dispatch a nested Hook.
	if (!bNext && ResultType != TEXT('v'))
	{
		const uint32 Required =
		    ResultType == TEXT('o') ? 8u : (ResultType == TEXT('b') ? 1u : uint32(ResultType - TEXT('0')));
		if (Capacity < Required)
		{
			Error = TEXT("Insufficient WASM reply capacity.");
			return false;
		}
	}
	const bool bOK = bNext ? Frame.Context.Next(Request, Result, Error) : Frame.Context.Invoke(Request, Result, Error);
	if (!bOK && Request.Service && !bFaulted)
	{
		// A revoked service or late ticket is a recoverable SDK failure.
		Written = -1;
		return true;
	}
	if (!bOK || bFaulted)
	{
		return false;
	}
	const uint32 Length = static_cast<uint32>(Result.Output.Num());
	if ((bNext ? Length != Size : !Request.Service && !CheckResult(ResultType, Result.Output)) || Length > Capacity ||
	    Length > BytesLeft || !Range(Destination, Length))
	{
		Error = TEXT("Invalid WASM reply size, projection or destination.");
		return false;
	}
	if (bSubscribe)
	{
		const auto Receipt = Result.Subscription.Pin();
		if (!Receipt || Receipt->InstanceId != Frame.InstanceId || Receipt->DelegateId != Token ||
		    !Receipt->Callback.OperationId.Equals(Subscription.Request.OperationId, ESearchCase::CaseSensitive) ||
		    !Receipt->Callback.SignatureId.Equals(Subscription.Request.SignatureId, ESearchCase::CaseSensitive))
		{
			Error = TEXT("Missing or mismatched WASM subscription receipt.");
			return false;
		}
		Subscription.Receipt = Receipt;
		Subscriptions.FindOrAdd(Frame.InstanceId).Add(Token, MoveTemp(Subscription));
	}
	else if (bUnsubscribe)
	{
		if (auto* Remaining = Subscriptions.Find(Frame.InstanceId))
		{
			Remaining->Remove(Token);
		}
	}
	if (Length)
	{
		FMemory::Memcpy(wasmtime_memory_data(Current, &Memory) + Destination, Result.Output.GetData(), Length);
	}
	BytesLeft -= Length;
	Written = static_cast<int32>(Length);
	return true;
}

bool FRuntime::Dispatch(uint64 InstanceId, const Env::FCall& Call, Env::IModCallContext& Context,
                        const Env::FEventSubscription* Event, Env::FReply& Reply, FString& Error)
{
	Reply = {};
	Error.Reset();
	const auto* Implementation = Instances.FindRef(InstanceId);
	if (!Implementation || !bReady || Depth >= Protocol::MaxDepth)
	{
		Error = TEXT("Inactive WASM instance or excessive dispatch depth.");
		return false;
	}
	uint32 Index;
	uint32 Width;
	uint32 Operations = 0;
	TConstArrayView<uint8> Payload = Call.Input;
	TArray<uint8> ServiceBytes;
	if (Call.Service)
	{
		// Copy the envelope before entering a VM that may reenter this store.
		const auto Write = [&ServiceBytes](auto Value)
		{ ServiceBytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value)); };
		const auto Text = [&](const FString& Value)
		{
			const FTCHARToUTF8 Bytes(*Value);
			Write(uint32(Bytes.Length()));
			ServiceBytes.Append(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
		};
		Write(static_cast<uint32>(Call.Service->Operation));
		Write(Call.Service->Ticket);
		Text(Call.OperationId);
		Text(Call.Service->Method);
		Text(Call.SignatureId);
		ServiceBytes.Append(Call.Input.GetData(), Call.Input.Num());
		Payload = ServiceBytes;
		Width = uint32(Payload.Num());
		Index = Protocol::ServiceDispatch;
	}
	else if (Call.Stage == TEXT("Asset"))
	{
		Width = 2 * sizeof(uint64);
		Index = Protocol::AssetDispatch;
	}
	else if (Event)
	{
		// A token reused in another World cannot stand in for the host's pinned registration.
		const uint32 Token = Event->DelegateId;
		const auto* Bound = Subscriptions.Find(InstanceId);
		const auto* Subscription = Bound ? Bound->Find(Token) : nullptr;
		if (!Subscription || Subscription->Receipt.Pin().Get() != Event ||
		    !Subscription->Request.OperationId.Equals(Call.OperationId, ESearchCase::CaseSensitive) ||
		    !Subscription->Request.SignatureId.Equals(Call.SignatureId, ESearchCase::CaseSensitive))
		{
			Error = TEXT("Unknown or expired WASM subscription.");
			return false;
		}
		Width = Subscription->Request.Width;
		Index = 0x80000000u | Token;
	}
	else
	{
		const Env::FCallbackDesc Key{Call.OperationId, Call.SignatureId, Call.Stage};
		const int32 Match = Implementation->Callbacks.IndexOfByPredicate([&](const FCallback& Callback)
		                                                                 { return Matches(Callback.Binding, Key); });
		if (Match == INDEX_NONE)
		{
			Error = TEXT("Unregistered WASM callback: ") + Call.OperationId;
			return false;
		}
		const FCallback& Callback = Implementation->Callbacks[Match];
		Index = static_cast<uint32>(Match);
		Width = Callback.Width;
		Operations = Callback.Operations;
	}
	if (Width != static_cast<uint32>(Payload.Num()) || Width >= Protocol::MaxBytes)
	{
		Error = TEXT("WASM callback payload width mismatch: ") + Call.OperationId;
		return false;
	}
	if (!Budget(DispatchFuel, Error))
	{
		return false;
	}
	if (Width > BytesLeft)
	{
		return Fault(TEXT("WASM dispatch transfer allowance exhausted."), Error);
	}
	BytesLeft -= Width;
	++Depth;
	ON_SCOPE_EXIT
	{
		--Depth;
	};
	TGuardValue<FFrame*> Suspend(Active, static_cast<FFrame*>(nullptr));
	uint32 Offset;
	const uint32 Capacity = Call.Service ? Protocol::MaxBytes : Width + 1;
	if (!Buffer(Capacity, Offset, Error))
	{
		return false;
	}
	if (Width)
	{
		FMemory::Memcpy(wasmtime_memory_data(Current, &Memory) + Offset, Payload.GetData(), Width);
	}

	FFrame Frame{Context, Call, InstanceId};
	int32 Size;
	{
		TGuardValue<FFrame*> Enter(Active, &Frame);
		if (!Run(UTF8_TO_TCHAR(Protocol::Dispatch.Name),
		         {I64(InstanceId), I32(Index), I32(Offset), I32(Width), I32(Capacity)}, Size, Error))
		{
			return false;
		}
	}
	if (Call.Stage.Equals(TEXT("On"), ESearchCase::CaseSensitive) && !Frame.bContinued)
	{
		return Fault(TEXT("WASM On callback did not consume Next."), Error);
	}
	if (Size < 1 || static_cast<uint32>(Size) > Capacity || static_cast<uint32>(Size) > BytesLeft ||
	    !Range(Offset, static_cast<uint32>(Size)))
	{
		return Fault(TEXT("Invalid WASM dispatch reply length."), Error);
	}
	const auto* Bytes = wasmtime_memory_data(Current, &Memory) + Offset;
	const uint8 Action = Bytes[0];
	if (Call.Service)
	{
		if (Action != Protocol::Continue)
		{
			return Fault(TEXT("A service cannot issue a Hook action."), Error);
		}
		BytesLeft -= static_cast<uint32>(Size);
		Reply.Output.Append(Bytes + 1, Size - 1);
		return true;
	}
	const bool bContinue = Action == Protocol::Continue && Size == 1;
	const bool bWrite = Action == Protocol::Write && (Operations & (1 | 4 | 8 | 16));
	const bool bStop = Action == Protocol::Stop && (Operations & 2);
	if (!bContinue && (!(bWrite || bStop) || static_cast<uint32>(Size) != Width + 1))
	{
		return Fault(TEXT("Invalid WASM callback action or output."), Error);
	}
	BytesLeft -= static_cast<uint32>(Size);
	if (!bContinue)
	{
		Reply.Action = bStop ? Env::ECallbackAction::Cancel : Env::ECallbackAction::Replace;
		Reply.Output.Append(Bytes + 1, Size - 1);
	}
	return true;
}

/** @brief The environment owns the instance. The weak store reference cannot
 * extend its lifetime beyond executor
 * shutdown or resurrect retired game
 * access.
 */
class FInstance final : public Env::IModInstance
{
public:
	FInstance(const TSharedPtr<FRuntime>& Runtime, uint64 Identity) : Store(Runtime), Id(Identity)
	{
	}
	~FInstance() override
	{
		Close();
	}

	bool Dispatch(const Env::FCall& Call, Env::IModCallContext& Context, Env::FReply& Reply, FString& Error) override
	{
		Reply = {};
		if (auto Runtime = Store.Pin(); Runtime && Id && IsInGameThread())
		{
			return Runtime->Dispatch(Id, Call, Context, nullptr, Reply, Error);
		}
		Error = TEXT("WASM dispatch requires a live Game Thread instance.");
		return false;
	}

	bool DispatchSubscription(const Env::FCall& Call, Env::IModCallContext& Context,
	                          const Env::FEventSubscription& Subscription, Env::FReply& Reply, FString& Error) override
	{
		Reply = {};
		if (auto Runtime = Store.Pin(); Runtime && Id && IsInGameThread())
		{
			return Runtime->Dispatch(Id, Call, Context, &Subscription, Reply, Error);
		}
		Error = TEXT("WASM subscription requires a live Game Thread instance.");
		return false;
	}

	void Close() override
	{
		if (auto Runtime = Store.Pin(); Runtime && Id)
		{
			Runtime->Destroy(Id);
		}
		Store.Reset();
		Id = 0;
	}

private:
	TWeakPtr<FRuntime> Store;
	uint64 Id;
};
#endif

class FExecutor final : public Env::IModExecutor
{
public:
	~FExecutor() override
	{
		Close();
	}

	Env::FExecutorId GetId() const override
	{
		return ExecutorId;
	}

	bool Prepare(const Env::FProgramView& Program, FString& Error) override
	{
#if UMF_WITH_WASMTIME
		if (Runtime || !IsInGameThread())
		{
			Error = TEXT("Prepare requires a fresh WASM executor on the Game Thread.");
			return false;
		}
		auto Candidate = MakeShared<FRuntime>();
		if (!Candidate->Prepare(Program, Error))
		{
			return false;
		}
		Runtime = Candidate;
		return true;
#else
		Error = TEXT("ModWASM unavailable for ") + Program.ModId +
		        TEXT(": this build has no WASM backend. Rebuild for the target with UMF_WITH_WASMTIME=1 ")
		            TEXT("and a Wasmtime C API static library with Pulley and Cranelift enabled.");
		return false;
#endif
	}

	bool GetCallbackOrder(const FString& ClassId, const Env::FCallbackDesc& Binding,
	                      Env::FCallbackOrder& Out) const override
	{
#if UMF_WITH_WASMTIME
		return Runtime && IsInGameThread() && Runtime->GetCallbackOrder(ClassId, Binding, Out);
#else
		return false;
#endif
	}

	bool Create(const Env::FClassDesc& Class, uint64 InstanceId, UObject&, TUniquePtr<Env::IModInstance>& Out,
	            FString& Error) override
	{
		Out.Reset();
#if UMF_WITH_WASMTIME
		if (Runtime && IsInGameThread())
		{
			if (!Runtime->Create(Class, InstanceId, Error))
			{
				return false;
			}
			Out = MakeUnique<FInstance>(Runtime, InstanceId);
			return true;
		}
#endif
		Error = TEXT("No prepared WASM store for ") + Class.ClassId;
		return false;
	}

	void Close() override
	{
#if UMF_WITH_WASMTIME
		Runtime.Reset();
#endif
	}

private:
#if UMF_WITH_WASMTIME
	TSharedPtr<FRuntime> Runtime;
#endif
};
} // namespace

TUniquePtr<Env::IModExecutor> MakeExecutor()
{
	return MakeUnique<FExecutor>();
}
} // namespace Mod::Wasm
