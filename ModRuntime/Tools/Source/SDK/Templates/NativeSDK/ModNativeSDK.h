// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeSDK.h
 * @brief Defines guest-owned objects, callbacks and WASM module exports.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "ModArchive.h"
#include "ModInstance.h"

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

/// Only callback identities, sizes and options cross the WASM boundary.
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
};

/// One object registry per host-issued implementation instance.
struct FWorld
{
	explicit FWorld(uint64 Id, const FClass& Class) : Binding{Id}, Implementation(Class)
	{
	}

	/** @brief Accesses the guest registries for this WASM store.
	 * @return Mutable map owning each registry and its root until Destroy
	 * or disposal of the entire store.
	 */
	static auto& Sessions()
	{
		static std::map<uint64, std::unique_ptr<FWorld>> Value;
		return Value;
	}

	/** @brief Locates a live implementation instance.
	 * @param Session Instance identity issued by the host.
	 * @return Borrowed registry or nullptr. Destroy and store disposal
	 * invalidate the pointer.
	 */
	static FWorld* Find(uint64 Session)
	{
		const auto Found = Sessions().find(Session);
		return Found == Sessions().end() ? nullptr : Found->second.get();
	}

	/** @brief Creates an object owned by the Mod in this instance.
	 * @tparam T Default-initializable UObject subclass defined by the Mod.
	 * @return Strong reference with a fresh session-local identity.
	 * @failure Traps on a closing registry, a game view, exhausted IDs or
	 * 4096 live objects.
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

	/** @brief Resolves a Mod-owned object within this instance.
	 * @param Id Local object identity assigned by New.
	 * @return Strong reference or null for an unknown or expired object.
	 */
	TStrongObjectPtr<UObject> Get(uint64 Id) const
	{
		const auto Found = Objects.find(Id);
		return Found == Objects.end() ? nullptr : Found->second.lock();
	}

	/** @brief Visits live Mod objects synchronously in identity order.
	 * @param Visit Receives each local ID and a strong reference to its object.
	 * @pre The visitor must leave the registry structure unchanged.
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

	/** @brief Accesses reflected types, including auxiliary classes.
	 * @return Mutable store-wide map from names to borrowed class descriptors.
	 * @details Init populates the map and Shutdown clears it.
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
	uint64 NextId = 0;
	uint32 DelegateId = 0;
	bool bClosing = false;
};

/** @brief Creates a Mod object in the currently executing instance.
 * @tparam T Default-initializable UObject subclass defined by the Mod.
 * @return Strong reference to the newly registered object.
 * @failure Traps outside dispatch or if the registry refuses creation.
 */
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
 * @details Lookup uses only the active instance's object table.
 */
inline TStrongObjectPtr<UObject> FindModObject(uint64 Id)
{
	const auto* Frame = FCallFrame::Current;
	const auto* World = Frame ? FWorld::Find(Frame->World.Session) : nullptr;
	return World ? World->Get(Id) : nullptr;
}

/** @brief Looks up a reflected class in this Mod's WASM store.
 * @param Name Registered class name, matched exactly.
 * @return Borrowed class descriptor or nullptr if the name is unknown.
 */
inline const UClass* FindModClass(FStringView Name)
{
	const auto& Types = FWorld::Classes();
	const auto Found = Types.find(Name);
	return Found == Types.end() ? nullptr : Found->second;
}

/// Hook stage numbers are kept compatible with ConfigureExtension.
inline constexpr FStringView Stages[]{"Pre", "Post", "Event", "On"};

/** @brief Records a compiler-resolved override without calling the host.
 * @tparam T Concrete Mod receiver class.
 * @tparam Owner SDK base declaring the virtual callback.
 * @tparam Method Pointer to the callback invoked on T.
 * @tparam Channel Generated identity, signature, payload width and options.
 * @tparam Stage Index into Stages for Pre, Post, Event or On.
 * @param Class Implementation descriptor receiving the callback.
 * @pre Each ordering list contains at most 32 names.
 */
template <class T, class Owner, auto Method, class Channel, uint32 Stage> void RegisterOverride(FClass& Class)
{
	constexpr auto Options = Channel::template Options<T, Stage>();
	static_assert(Options.Before.size() <= 32 && Options.After.size() <= 32);
	Class.Callbacks.push_back({Channel::Id, Channel::Signature, Stages[Stage], Options, Channel::Width,
	                           [](UObject& Object) { (static_cast<T&>(Object).*Method)(); }});
}

/** @brief Move-only handle to a host event subscription.
 * @details Release outside the owning session's frame drops the local
 * receiver immediately. The host revokes outstanding tokens on Close.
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

	/// Disarms the binding before a host call can reenter the guest.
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

/** @brief Subscribes to a host event in the active caller's scope.
 * @tparam T Mod class receiving the event.
 * @tparam Method Parameterless member invoked on the receiver.
 * @tparam Channel Generated event ID, signature and payload width.
 * @param Receiver Live object registered in this instance, borrowed by ID.
 * @return Move-only handle that releases the subscription on destruction.
 * @failure Traps on a missing or closing session, a foreign receiver,
 * exhausted tokens, a full delegate table or host refusal.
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

	/** @brief Creates a guest root for a registered factory before dispatch.
	 * @tparam T Concrete, default-initializable direct subclass of the SDK
	 * interface or UModInstance.
	 * @param Instance Unused nonzero identity issued by the host.
	 * @param Entry Generated factory name for T.
	 * @pre The generated factory pairs T with its matching Entry.
	 * @return Zero on registration or -1 for an unready module, an invalid
	 * or reused identity, an active dispatch or an unknown factory.
	 */
	template <class T> int32 Create(uint64 Instance, FStringView Entry)
	{
		static_assert(!T::UMFAbstract && std::default_initializable<T>);
		if constexpr (!std::derived_from<T, UModInstance>)
		{
			static_assert(std::same_as<typename T::UMFSuper, typename T::UMFInterface>);
		}
		else
		{
			static_assert(std::same_as<typename T::UMFSuper, UModInstance>);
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

	/** @brief Serializes the API, class and callback declarations.
	 * @param Output Writable guest memory for the complete descriptor.
	 * @param Capacity Available bytes at Output.
	 * @return Bytes written or -1 if the module is unready, Output is null
	 * or the descriptor exceeds Capacity.
	 * @details Only declaration identities and metadata leave the guest.
	 * Function and object addresses stay local to this store.
	 * @failure Encoding traps if the descriptor exceeds wire limits.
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

	/** @brief Invokes one registered callback synchronously.
	 * @param Instance Live implementation identity issued by the host.
	 * @param Index Callback ordinal or delegate ID with the high bit set.
	 * @param Data Payload buffer overwritten by the action byte and result.
	 * @param Length Input byte count matching the declared payload width.
	 * @param Capacity Writable bytes including the action, up to
	 * Wire::MaxBytes.
	 * @return Bytes written or -1 for invalid state, binding, width or space.
	 * An expired delegate receiver produces a one-byte Continue action.
	 * @details Pins the receiver and copies its descriptor before user code
	 * can reenter another instance or change a subscription.
	 */
	int32 Dispatch(uint64 Instance, uint32 Index, uint8* Data, uint32 Length, uint32 Capacity)
	{
		auto* World = FWorld::Find(Instance);
		if (!bReady || !World || World->bClosing || !Data || Length >= Capacity || Capacity > Wire::MaxBytes)
		{
			return -1;
		}
		auto Receiver = World->Root;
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

	/** @brief Clears strong references, subscriptions and the guest root.
	 * @param Instance Host-issued identity of the registry to release.
	 * @return Zero after removal or -1 for an unknown instance or active call.
	 * @details Teardown cannot perform game calls. The host discards trapped
	 * stores without running guest destructors.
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
