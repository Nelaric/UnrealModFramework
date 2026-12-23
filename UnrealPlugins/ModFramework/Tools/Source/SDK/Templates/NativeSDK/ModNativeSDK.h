// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeSDK.h
 * @brief Defines guest-owned objects, callbacks and WASM module exports.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "ModArchive.h"
#include "ModAsset.h"
#include "ModInstance.h"
#include "ModService.h"

#include <functional>
#include <map>

namespace Mod::Native
{
/// Explicit policy requested by a Hook or Event override.
struct FExtensionOptions
{
	/// Records the operations selected for the extension options.
	uint32 Operations = UMF_ExtensionObserve;
	/// Priority used to order entries at the same dispatch stage.
	int32 Priority = 0;
	/// Records the before selected for the extension options.
	std::span<const char* const> Before;
	/// Records the after selected for the extension options.
	std::span<const char* const> After;
};

struct FWorld;

/** @brief A binding is module-local. Only its strings, sizes and options are
 * serialized.
 */
struct FCallback
{
	FStringView Id;
	FStringView Signature;
	FStringView Stage;
	FExtensionOptions Options;
	uint32 Width;
	void (*Invoke)(UObject&);
};

/// An implementation owns no UE state and never selects the dispatch order.
struct FClass
{
	FStringView Id;
	FStringView Parent;
	FStringView Entry;
	bool bPersistent;
	std::vector<FCallback> Callbacks;
	std::vector<FServiceMethod> Services;
};

/// One object registry per host-issued implementation instance.
struct FWorld
{
	explicit FWorld(uint64 Id, const FClass& Class) : Binding{Id}, Implementation(Class)
	{
	}

	/** @brief Stores own all guest roots until Destroy or store disposal.
	 * @return The store's registry of active Mod instances.
	 */
	static auto& Sessions()
	{
		static std::map<uint64, std::unique_ptr<FWorld>> Value;
		return Value;
	}

	/** @brief Returns a borrowed registry for a live instance.
	 * @param Session Identifier issued for the instance by the host.
	 * @return The live instance registry, or null after teardown.
	 */
	static FWorld* Find(uint64 Session)
	{
		const auto Found = Sessions().find(Session);
		return Found == Sessions().end() ? nullptr : Found->second.get();
	}

	/** @brief Creates one Mod object, never a game view or a native handle.
	 * @tparam T Concrete guest object type to construct.
	 * @return A strong reference to the newly registered object.
	 */
	template <class T> TStrongObjectPtr<T> New()
	{
		static_assert(std::derived_from<T, UObject> && std::default_initializable<T>);
		std::erase_if(Objects, [](const auto& Item) { return Item.second.expired(); });
		if (bClosing || T::StaticClass().IsGameView() || NextId == UINT64_MAX || Objects.size() >= 4096)
		{
			Fail();
		}
		auto Object = std::make_shared<T>();
		Object->ObjectId = ++NextId;
		Objects.emplace(NextId, Object);
		return Object;
	}

	/** @brief Only Mod-owned objects from this instance can be addressed.
	 * @param Id Instance-local identity assigned at object creation.
	 * @return A live object reference, or null for unknown or expired IDs.
	 */
	TStrongObjectPtr<UObject> Get(uint64 Id) const
	{
		const auto Found = Objects.find(Id);
		return Found == Objects.end() ? nullptr : Found->second.lock();
	}

	/** @brief Invokes a synchronous visitor on each live Mod object.
	 * @param Visit Receives each object's identifier and a temporary strong
	 * reference.
	 */
	void VisitObjects(std::function<void(uint64, TStrongObjectPtr<UObject>)> Visit) const
	{
		for (const auto& [Id, Reference] : Objects)
		{
			if (auto Object = Reference.lock())
			{
				Visit(Id, std::move(Object));
			}
		}
	}

	/** @brief Class metadata belongs to this store, including auxiliary
	 * reflected types.
	 * @return The mapping of class names to descriptors for this store.
	 */
	static auto& Classes()
	{
		static std::map<FStringView, const UClass*> Value;
		return Value;
	}

	/// A manual subscription borrows its receiver by local object ID.
	struct FDelegate
	{
		uint64 Receiver;
		FCallback Callback;
	};

	FWorldBinding Binding;
	const FClass& Implementation;
	std::map<uint64, TWeakObjectPtr<UObject>> Objects;
	TStrongObjectPtr<UObject> Root;
	std::map<uint32, FDelegate> Delegates;
	FServiceContinuations ServiceRequests;
	FAssetContinuations AssetRequests;
	uint64 NextId = 0;
	uint32 DelegateId = 0;
	bool bClosing = false;
};

inline FAssetContinuations& AssetContinuations()
{
	auto* World = FWorld::Find(CurrentWorld().Session);
	if (!World || World->bClosing)
	{
		Fail();
	}
	return World->AssetRequests;
}

inline FServiceContinuations& Service::Continuations()
{
	auto* World = FWorld::Find(CurrentWorld().Session);
	if (!World || World->bClosing)
	{
		Fail();
	}
	return World->ServiceRequests;
}

template <class T> TStrongObjectPtr<T> NewObject()
{
	auto* Frame = FCallFrame::Current;
	auto* World = Frame ? FWorld::Find(Frame->World.Session) : nullptr;
	if (!World)
	{
		::Mod::Native::Fail();
	}
	return World->New<T>();
}

/** @brief Resolves a Mod-owned object visible to the active session.
 * @param Id Session-local object identity.
 * @return A strong reference, or null when the identity is unavailable.
 * @details World sessions can also resolve objects from their parent.
 */
inline TStrongObjectPtr<UObject> FindModObject(uint64 Id)
{
	const auto* Frame = FCallFrame::Current;
	const auto* World = Frame ? FWorld::Find(Frame->World.Session) : nullptr;
	return World ? World->Get(Id) : nullptr;
}

/** @brief Returns the descriptor of a reflected object type in the current
 * Mod.
 * @param Name Name supplied for the current operation.
 * @return The mod class, or nullptr if unavailable.
 */
inline const UClass* FindModClass(FStringView Name)
{
	const auto& Types = FWorld::Classes();
	const auto Found = Types.find(Name);
	return Found == Types.end() ? nullptr : Found->second;
}

/// Hook stage numbers are kept compatible with ConfigureExtension.
inline constexpr FStringView Stages[]{"Pre", "Post", "Event", "On"};

/** @brief Record real compiler-resolved overrides. No host operations run
 * during discovery.
 * @tparam T Concrete implementation type that receives the callback.
 * @tparam Owner Class declaring the selected override.
 * @tparam Method Member function selected by the generated binding.
 * @tparam Channel SDK declaration of the operation and its signature.
 * @tparam Stage Index of the callback stage in the SDK stage table.
 * @param Class Implementation descriptor that receives the new callback.
 */
template <class T, class Owner, auto Method, class Channel, uint32 Stage> void RegisterOverride(FClass& Class)
{
	constexpr auto Options = Channel::template Options<T, Stage>();
	static_assert(Options.Before.size() <= 32 && Options.After.size() <= 32);
	Class.Callbacks.push_back({Channel::Id, Channel::Signature, Stages[Stage], Options, Channel::Width,
	                           [](UObject& Object) { (static_cast<T&>(Object).*Method)(); }});
}

/** @brief A move-only subscription. Releasing outside the root's frame drops
 * the local receiver immediately. The game revokes outstanding tokens on
 * Close.
 */
class FDelegateHandle
{
public:
	FDelegateHandle() = default;
	FDelegateHandle(uint64 InSession, uint32 InToken) : Session(InSession), Token(InToken)
	{
	}
	~FDelegateHandle()
	{
		Reset();
	}
	FDelegateHandle(const FDelegateHandle&) = delete;
	FDelegateHandle& operator=(const FDelegateHandle&) = delete;
	FDelegateHandle(FDelegateHandle&& Other) noexcept : Session(Other.Session), Token(std::exchange(Other.Token, 0))
	{
	}
	FDelegateHandle& operator=(FDelegateHandle&& Other) noexcept
	{
		if (this != &Other)
		{
			Reset();
			Session = Other.Session;
			Token = std::exchange(Other.Token, 0);
		}
		return *this;
	}

	/** @brief Disarms locally before calling the host, so reentry cannot reuse
	 * the binding.
	 */
	void Reset() noexcept
	{
		if (const uint32 Id = std::exchange(Token, 0))
		{
			if (auto* World = FWorld::Find(Session); World && !World->bClosing)
			{
				World->Delegates.erase(Id);
				if (FCallFrame::Current && CurrentWorld().Session == Session)
				{
					FBytes Input;
					Put(Input, Id);
					Request(Wire::Unsubscribe, Input);
				}
			}
		}
	}

private:
	uint64 Session = 0;
	uint32 Token = 0;
};

/** @brief Registers an event with the current caller scope, never with a
 * local scheduler.
 * @tparam T Registered guest type of the receiving object.
 * @tparam Method Member function to invoke for each event.
 * @tparam Channel Published event identity and input projection.
 * @param Receiver Live object in the current instance that owns the
 * handler.
 * @return A handle that controls the lifetime of the subscription.
 */
template <class T, auto Method, class Channel> FDelegateHandle BindDelegate(T& Receiver)
{
	static_assert(std::is_invocable_r_v<void, decltype(Method), T&>);
	const auto Session = CurrentWorld().Session;
	auto* World = FWorld::Find(Session);
	if (!World || World->bClosing || World->Get(Receiver.GetObjectId()).get() != &Receiver ||
	    World->Delegates.size() >= 4096 || World->DelegateId >= 0x7fffffff)
	{
		Fail();
	}
	const uint32 Id = ++World->DelegateId;
	FCallback Callback{Channel::Id, Channel::Signature, "Event",
	                   {},          Channel::Width,     [](UObject& Object) { (static_cast<T&>(Object).*Method)(); }};
	World->Delegates.emplace(Id, FWorld::FDelegate{Receiver.GetObjectId(), Callback});
	FBytes Input;
	Put(Input, Id);
	PutText(Input, Channel::Id);
	PutText(Input, Channel::Signature);
	Put(Input, Channel::Width);
	Request(Wire::Subscribe, Input);
	return FDelegateHandle(Session, Id);
}

inline void ClearStrongReferences(UObject& Object)
{
	for (const UStruct* Type = &Object.GetClass(); Type; Type = Type->GetSuperStruct())
	{
		for (const auto& Property : Type->GetProperties())
		{
			if (Property.ValueKind == ValueKind<TStrongObjectPtr<UObject>>())
			{
				Property.Write(Object, TStrongObjectPtr<UObject>{});
			}
		}
	}
}

/// Releases isolated reference cycles in the current Mod session.
inline void CollectModGarbage()
{
	const auto* Frame = FCallFrame::Current;
	const auto* World = Frame ? FWorld::Find(Frame->World.Session) : nullptr;
	if (!World || World->bClosing)
	{
		::Mod::Native::Fail();
	}
	struct FEntry
	{
		TStrongObjectPtr<UObject> Object;
		std::vector<uint64> Edges;
		long Incoming = 0;
		bool bLive = false;
	};
	std::map<uint64, FEntry> Graph;
	World->VisitObjects([&Graph](uint64 Id, TStrongObjectPtr<UObject> Object)
	                    { Graph.emplace(Id, FEntry{std::move(Object), {}, 0, false}); });
	for (auto& [Id, Entry] : Graph)
	{
		for (const UStruct* Type = &Entry.Object->GetClass(); Type; Type = Type->GetSuperStruct())
		{
			for (const auto& Property : Type->GetProperties())
			{
				if (Property.ValueKind == ValueKind<TStrongObjectPtr<UObject>>())
				{
					const auto Target = std::get<TStrongObjectPtr<UObject>>(Property.Read(*Entry.Object));
					const auto Other = Target ? Graph.find(Target->GetObjectId()) : Graph.end();
					if (Other != Graph.end() && Other->second.Object == Target)
					{
						Entry.Edges.push_back(Other->first);
						++Other->second.Incoming;
					}
				}
			}
		}
	}
	std::vector<uint64> Live;
	for (const auto& [Id, Entry] : Graph)
	{
		if (Entry.Object.use_count() > 1 + Entry.Incoming)
		{
			Live.push_back(Id);
		}
	}
	while (!Live.empty())
	{
		auto& Entry = Graph.at(Live.back());
		Live.pop_back();
		if (!std::exchange(Entry.bLive, true))
		{
			Live.insert(Live.end(), Entry.Edges.begin(), Entry.Edges.end());
		}
	}
	for (auto& [Id, Entry] : Graph)
	{
		if (!Entry.bLive)
		{
			ClearStrongReferences(*Entry.Object);
		}
	}
}

/// Per-store registry. Entries become immutable when explicit Init completes.
struct FProgram
{
	struct FOperation
	{
		FStringView Id;
		FStringView Signature;
		FStringView Shape;
	};
	std::vector<FOperation> APIs;
	std::vector<FClass> Classes;
	std::array<FBytes, Wire::MaxDepth + 1> Buffers;
	bool bReady = false;

	static FProgram& Get()
	{
		static FProgram Program;
		return Program;
	}

	/** @brief Reject the wrong class or a reused identity without running game
	 * logic.
	 * @tparam T Concrete Mod type selected by the generated entry point.
	 * @param Instance Nonzero host identity for the new instance.
	 * @param Entry Published class entry that the host requested.
	 * @return Zero on creation, or minus one if admission failed.
	 */
	template <class T> int32 Create(uint64 Instance, FStringView Entry)
	{
		static_assert(!T::UMFAbstract && std::default_initializable<T>);
		if constexpr (!std::derived_from<T, UModInstance>)
		{
			static_assert(std::same_as<typename T::Super, typename T::UMFInterface>);
		}
		else
		{
			static_assert(std::same_as<typename T::Super, UModInstance>);
		}
		if (!bReady || !Instance || FWorld::Find(Instance) || FCallFrame::Current)
		{
			return -1;
		}
		for (const auto& Class : Classes)
		{
			if (Class.Entry == Entry)
			{
				auto World = std::make_unique<FWorld>(Instance, Class);
				World->Root = World->New<T>();
				FWorld::Sessions().emplace(Instance, std::move(World));
				return 0;
			}
		}
		return -1;
	}

	/** @brief Serializes declaration identities, never function or object
	 * addresses.
	 * @param Output Guest buffer for the serialized program description.
	 * @param Capacity Maximum number of writable bytes at Output.
	 * @return The byte count written, or minus one if serialization failed.
	 */
	int32 Describe(uint8* Output, uint32 Capacity) const
	{
		if (!bReady || !Output)
		{
			return -1;
		}
		FBytes Data;
		Put(Data, Wire::Version);
		Put(Data, static_cast<uint32>(APIs.size()));
		for (const auto& API : APIs)
		{
			PutText(Data, API.Id);
			PutText(Data, API.Signature);
			PutText(Data, API.Shape);
		}
		Put(Data, static_cast<uint32>(Classes.size()));
		for (const auto& Class : Classes)
		{
			PutText(Data, Class.Id);
			PutText(Data, Class.Parent);
			PutText(Data, Class.Entry);
			Put(Data, uint8(Class.bPersistent));
			Put(Data, static_cast<uint32>(Class.Services.size()));
			for (const auto& Method : Class.Services)
			{
				PutText(Data, Method.Service);
				PutText(Data, Method.Method);
				PutText(Data, Method.Signature);
			}
			Put(Data, static_cast<uint32>(Class.Callbacks.size()));
			for (const auto& Callback : Class.Callbacks)
			{
				PutText(Data, Callback.Id);
				PutText(Data, Callback.Signature);
				PutText(Data, Callback.Stage);
				Put(Data, Callback.Width);
				Put(Data, Callback.Options.Operations);
				Put(Data, Callback.Options.Priority);
				for (const auto Names : {Callback.Options.Before, Callback.Options.After})
				{
					Put(Data, static_cast<uint32>(Names.size()));
					for (const auto* Name : Names)
					{
						PutText(Data, Name);
					}
				}
			}
		}
		if (Data.size() > Capacity)
		{
			return -1;
		}
		std::memcpy(Output, Data.data(), Data.size());
		return static_cast<int32>(Data.size());
	}

	/** @brief A callback may synchronously enter another instance. Copy its
	 * descriptor and pin the receiver before user code can change a manual
	 * subscription.
	 * @param Instance Active instance selected by the host.
	 * @param Index Callback slot or high-bit-tagged manual delegate identifier.
	 * @param Data Input buffer reused for the action and encoded result.
	 * @param Length Number of input bytes available before invocation.
	 * @param Capacity Size of the buffer shared by input and reply.
	 * @return Reply length including the action byte, or minus one on failure.
	 */
	int32 Dispatch(uint64 Instance, uint32 Index, uint8* Data, uint32 Length, uint32 Capacity)
	{
		auto* World = FWorld::Find(Instance);
		if (!bReady || !World || World->bClosing || !Data || Length >= Capacity || Capacity > Wire::MaxBytes)
		{
			return -1;
		}
		auto Receiver = World->Root;
		if (Index == Wire::AssetDispatch)
		{
			FCallFrame Frame(*Receiver, World->Binding, {Data, Length}, 0);
			std::span<const uint8> Payload(Data, Length);
			const auto Ticket = Take<uint64>(Payload);
			const auto Result = Take<uint64>(Payload);
			auto Callback = World->AssetRequests.extract(Ticket);
			if (Callback.empty() || !Payload.empty())
			{
				return -1;
			}
			if (Result != std::numeric_limits<uint64>::max())
			{
				Callback.mapped()(Result);
			}
			Data[0] = Wire::Continue;
			return 1;
		}
		if (Index == Wire::ServiceDispatch)
		{
			FCallFrame Frame(*Receiver, World->Binding, {Data, Length}, 0);
			FBytes Output;
			if (!Service::Dispatch(*Receiver, World->Implementation.Services, World->ServiceRequests, {Data, Length},
			                       Output) ||
			    Output.size() >= Capacity)
			{
				return -1;
			}
			Data[0] = Wire::Continue;
			if (!Output.empty())
			{
				std::memcpy(Data + 1, Output.data(), Output.size());
			}
			return int32(Output.size() + 1);
		}
		FCallback Callback{};
		if (Index & 0x80000000u)
		{
			const auto Found = World->Delegates.find(Index & 0x7fffffffu);
			if (Found == World->Delegates.end())
			{
				return -1;
			}
			Callback = Found->second.Callback;
			Receiver = World->Get(Found->second.Receiver);
			if (!Receiver)
			{
				Data[0] = Wire::Continue;
				return 1;
			}
		}
		else
		{
			if (Index >= World->Implementation.Callbacks.size())
			{
				return -1;
			}
			Callback = World->Implementation.Callbacks[Index];
		}
		if (Callback.Width != Length)
		{
			return -1;
		}
		FCallFrame Frame(*Receiver, World->Binding, {Data, Length}, Callback.Options.Operations);
		Callback.Invoke(*Receiver);
		if (Frame.Output.size() >= Capacity)
		{
			return -1;
		}
		Data[0] = Frame.Action;
		if (!Frame.Output.empty())
		{
			std::memcpy(Data + 1, Frame.Output.data(), Frame.Output.size());
		}
		return static_cast<int32>(Frame.Output.size() + 1);
	}

	/** @brief Explicit teardown cannot perform game calls. A trapped store is
	 * discarded by the host without entering any of these guest destructors.
	 * @param Instance Live guest instance whose object graph should be
	 * released.
	 * @return Zero on teardown, or minus one for a missing or active instance.
	 */
	int32 Destroy(uint64 Instance)
	{
		auto* World = FWorld::Find(Instance);
		if (!World || FCallFrame::Current)
		{
			return -1;
		}
		World->bClosing = true;
		World->VisitObjects([](uint64, const auto& Object) { ClearStrongReferences(*Object); });
		World->Delegates.clear();
		World->ServiceRequests.clear();
		World->Root.reset();
		FWorld::Sessions().erase(Instance);
		return 0;
	}
};

#if defined(UMF_WASM_REGISTRATION)
/// These bodies occur exactly once, in the generated registration unit.
void RegisterCompiledTypes(FProgram&);
void RegisterGameAPIs(FProgram&);

// wasm-ld --no-entry supplies no CRT. Call constructors exactly once,
// before touching the registry and while the host forbids all imports.
extern "C" void __wasm_call_ctors();
extern "C" UMF_WASM_INIT int32 InitializeModule()
{
	static bool bInitialized = false;
	if (std::exchange(bInitialized, true))
	{
		return -1;
	}
	__wasm_call_ctors();
	auto& Program = FProgram::Get();
	if (Program.bReady)
	{
		return -1;
	}
	RegisterGameAPIs(Program);
	RegisterCompiledTypes(Program);
	Program.bReady = true;
	return Wire::Version;
}

extern "C" UMF_WASM_BUFFER uint8* TransferBuffer(uint32 Depth, uint32 Capacity)
{
	auto& Program = FProgram::Get();
	if (!Program.bReady || !Capacity || Capacity > Wire::MaxBytes || Depth > Wire::MaxDepth)
	{
		return nullptr;
	}
	auto& Bytes = Program.Buffers[Depth];
	Bytes.resize(Capacity);
	return Bytes.data();
}

extern "C" UMF_WASM_DESCRIBE int32 DescribeModule(uint8* Output, uint32 Capacity)
{
	return FProgram::Get().Describe(Output, Capacity);
}

extern "C" UMF_WASM_DISPATCH int32 DispatchObject(uint64 Id, uint32 Index, uint8* Data, uint32 Length, uint32 Capacity)
{
	return FProgram::Get().Dispatch(Id, Index, Data, Length, Capacity);
}

extern "C" UMF_WASM_DESTROY int32 DestroyObject(uint64 Id)
{
	return FProgram::Get().Destroy(Id);
}

extern "C" UMF_WASM_SHUTDOWN int32 ShutdownModule()
{
	auto& Program = FProgram::Get();
	if (!Program.bReady || FCallFrame::Current || !FWorld::Sessions().empty())
	{
		return -1;
	}
	Program.bReady = false;
	Program.Classes.clear();
	Program.APIs.clear();
	FWorld::Classes().clear();
	return 0;
}
#endif
} // namespace Mod::Native
