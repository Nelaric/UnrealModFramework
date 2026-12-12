// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeSDK.h
 * @brief Defines helpers shared by native author SDK clients.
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

/// Holds the native Mod object registry for a World or GameInstance session.
struct FWorld
{
	/** @brief Initializes the SDK registry for an active session.
	 * @param InBinding Host callbacks and the token issued to this session.
	 * @param InGameInstance Borrowed parent session, or nullptr for a root.
	 */
	explicit FWorld(FWorldBinding InBinding, FWorld* InGameInstance = nullptr)
	    : Binding(InBinding), GameInstance(InGameInstance)
	{
	}

	/// Owned sessions released with the world.
	static inline thread_local std::map<uint64, std::unique_ptr<FWorld>> Sessions;

	/** @brief Looks up the session used by the world.
	 * @param Session Session token identifying the caller's current scope.
	 * @return World result for find.
	 */
	static FWorld* Find(uint64 Session)
	{
		const auto Found = Sessions.find(Session);
		return Found == Sessions.end() ? nullptr : Found->second.get();
	}

	/** @brief Returns the new associated with the world.
	 * @tparam T Value type carried or operated on by this template.
	 * @return Computed result for new.
	 */
	template <class T> TStrongObjectPtr<T> New()
	{
		static_assert(std::derived_from<T, UObject> && std::default_initializable<T>);
		if (T::StaticClass().IsGameView())
		{
			throw FError{UMF_ExtensionDenied};
		}
		auto& Id = GameInstance ? GameInstance->NextId : NextId;
		if (bClosing || Id == std::numeric_limits<uint64>::max())
		{
			throw FError{UMF_ExtensionExpired};
		}
		std::erase_if(Objects, [](const auto& Entry) { return Entry.second.expired(); });
		if (GameInstance)
		{
			std::erase_if(GameInstance->Objects, [](const auto& Entry) { return Entry.second.expired(); });
		}
		if (Objects.size() + (GameInstance ? GameInstance->Objects.size() : 0) >= 4096)
		{
			throw FError{UMF_ExtensionConflict};
		}
		auto Object = std::make_shared<T>();
		Object->ObjectId = ++Id;
		Objects.emplace(Object->GetObjectId(), Object);
		return Object;
	}

	/** @brief Returns the ID used by the world.
	 * @param Id Identifier used to select the ID.
	 * @return Object result for get.
	 */
	TStrongObjectPtr<UObject> Get(uint64 Id) const
	{
		const auto Found = Objects.find(Id);
		if (Found != Objects.end())
		{
			return Found->second.lock();
		}
		return GameInstance ? GameInstance->Get(Id) : nullptr;
	}

	/** @brief Visits live objects in the game instance and this world.
	 * @param Visit Callable that receives the object ID and an owning reference.
	 * @pre Visit contains a callable.
	 */
	void VisitObjects(std::function<void(uint64, TStrongObjectPtr<UObject>)> Visit) const
	{
		if (GameInstance)
		{
			GameInstance->VisitObjects(Visit);
		}
		for (const auto& [Id, Reference] : Objects)
		{
			if (auto Object = Reference.lock())
			{
				Visit(Id, std::move(Object));
			}
		}
	}

	/** @brief Flag consulted when handling is concrete extension in the world.
	 * @tparam T Value type carried or operated on by this template.
	 */
	template <class T>
	static constexpr bool IsConcreteExtension =
	    !T::UMFAbstract && std::default_initializable<T> &&
	    (std::derived_from<T, UModInstance> || requires { typename T::UMFInterface; });

	/** @brief Adds the class in the world.
	 * @tparam T Value type carried or operated on by this template.
	 * @tparam TModClasses Mod classes type or value selected by the caller.
	 */
	template <class T, class... TModClasses> void AddClass()
	{
		const auto& Class = T::StaticClass();
		if (!Classes.emplace(Class.GetName(), &Class).second)
		{
			throw FError{UMF_ExtensionConflict};
		}
		constexpr bool bHasConcreteDescendant =
		    ((!std::same_as<TModClasses, T> && std::derived_from<TModClasses, T> && IsConcreteExtension<TModClasses>) ||
		     ...);
		if constexpr (IsConcreteExtension<T> && !bHasConcreteDescendant)
		{
			if constexpr (std::derived_from<T, UModInstance>)
			{
				if (GameInstance)
				{
					if constexpr (requires { typename T::UMFInterface; })
					{
						for (const auto& Root : GameInstance->Roots)
						{
							if (&Root->GetClass() == &Class)
							{
								T::UMFInterface::template UMFRegister<T>(*this, static_cast<T&>(*Root));
								break;
							}
						}
					}
					return;
				}
			}
			else if (Binding.GameInstanceHost)
			{
				return;
			}
			auto Object = New<T>();
			Roots.push_back(Object);
			if constexpr (requires { typename T::UMFInterface; })
			{
				if (Binding.Host)
				{
					T::UMFInterface::template UMFRegister<T>(*this, *Object);
				}
			}
		}
	}

	/// Records the binding selected for the world.
	FWorldBinding Binding;
	/// Borrowed parent session, valid until this World closes.
	FWorld* GameInstance;
	/// Lookup table for classes maintained by the session.
	std::map<FStringView, const UClass*> Classes;
	/// Weak Unreal object reference for the objects in the world.
	std::map<uint64, TWeakObjectPtr<UObject>> Objects;
	/// Keeps the roots alive while the world owns this record.
	std::vector<TStrongObjectPtr<UObject>> Roots;
	/// Identifier used by the world to match the next.
	uint64 NextId = 0;
	/// Identifier used by the world to match the delegate.
	uint64 DelegateId = 0;
	/// Flag consulted when handling loaded in the world.
	bool bLoaded = false;
	/// Records whether the world is ready.
	bool bReady = false;
	/// Flag consulted when handling closing in the world.
	bool bClosing = false;
};

/** @brief Constructs a Mod-owned object in the active session.
 * @tparam T Mod object type to construct.
 * @return A strong reference to the object.
 * @throws FError If the session is unavailable or rejects the allocation.
 */
template <class T> TStrongObjectPtr<T> NewObject()
{
	auto* Frame = FCallFrame::Current;
	auto* World = Frame ? FWorld::Find(Frame->World.Session) : nullptr;
	if (!World)
	{
		throw FError{UMF_ExtensionNotReady};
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
	const auto* Frame = FCallFrame::Current;
	const auto* World = Frame ? FWorld::Find(Frame->World.Session) : nullptr;
	if (World)
	{
		const auto Found = World->Classes.find(Name);
		if (Found != World->Classes.end())
		{
			return Found->second;
		}
	}
	return nullptr;
}

/** @brief Invokes the extension for the native author SDK.
 * @param Id Identifier used to select the ID.
 * @param Call Call supplied for the current operation.
 * @param Reply Reply supplied for the current operation.
 * @tparam T Value type carried or operated on by this template.
 * @tparam Method Method type or value selected by the caller.
 * @tparam Channel Channel type or value selected by the caller.
 * @tparam Stage Stage type or value selected by the caller.
 * @return Uint 32 UMF extension call result for invoke extension.
 */
template <class T, auto Method, class Channel, uint32 Stage>
uint32 UMF_EXTENSION_CALL InvokeExtension(uint64 Id, const UMF_ExtensionCallV0* Call, UMF_ExtensionReplyV0* Reply)
{
	if (!Call || Call->StructSize != sizeof(*Call) || !Reply || Reply->StructSize != sizeof(*Reply) ||
	    Call->ValueSize != sizeof(typename Channel::FValue) || Reply->ValueSize != Call->ValueSize || !Reply->Value ||
	    !Call->Value)
	{
		return UMF_ExtensionSignature;
	}
	auto* World = FWorld::Find(Call->Session);
	if (!World || !World->bLoaded || World->bClosing)
	{
		return UMF_ExtensionExpired;
	}
	const auto Target = World->Get(Id);
	auto* Object = dynamic_cast<T*>(Target.get());
	if (!Object)
	{
		return Stage == UMF_ExtensionEvent ? UMF_ExtensionOk : UMF_ExtensionUnavailable;
	}
	constexpr auto Options = Channel::template Options<T, Stage>();
	FCallFrame Frame(*Object, World->Binding, Call, Reply, Options.Operations);
	try
	{
		(Object->*Method)();
		return Frame.Failure;
	}
	catch (const FError& Error)
	{
		return Error.Code <= UMF_ExtensionCallbackFailed ? Error.Code : UMF_ExtensionCallbackFailed;
	}
	catch (...)
	{
		return UMF_ExtensionCallbackFailed;
	}
}

/** @brief Registers the override in the native author SDK.
 * @param World World whose extension or API state is being accessed.
 * @param Object Object supplied for the current operation.
 * @tparam T Value type carried or operated on by this template.
 * @tparam Owner Owning class of the member being described.
 * @tparam Method Method type or value selected by the caller.
 * @tparam Channel Channel type or value selected by the caller.
 * @tparam Stage Stage type or value selected by the caller.
 */
template <class T, class Owner, auto Method, class Channel, uint32 Stage>
void RegisterOverride(FWorld& World, const T& Object)
{
	constexpr auto Options = Channel::template Options<T, Stage>();
	if (Options.Before.size() > 32 || Options.After.size() > 32)
	{
		throw FError{UMF_ExtensionInvalid};
	}
	const auto Key = Object.GetClass().GetName();
	using Interface = typename T::UMFInterface;
	constexpr bool bInherited = !std::is_same_v<Interface, Owner>;
	const UMF_ExtensionRegistrationV0 Registration{sizeof(UMF_ExtensionRegistrationV0),
	                                               Stage,
	                                               Options.Operations,
	                                               Options.Priority,
	                                               Channel::Id,
	                                               Channel::Signature,
	                                               Key.data(),
	                                               Object.GetObjectId(),
	                                               &InvokeExtension<T, Method, Channel, Stage>,
	                                               Options.Before.data(),
	                                               Options.After.data(),
	                                               static_cast<uint32>(Options.Before.size()),
	                                               static_cast<uint32>(Options.After.size()),
	                                               bInherited ? Interface::GameTypeId.data() : nullptr};
	uint64 Token = 0;
	Check(World.Binding.Host->Register(World.Binding.Session, &Registration, &Token));
}

/** @brief Owns one native Event subscription token.
 * @pre Reset, move assignment and destruction run on the Game Thread.
 * @details Moving transfers the token. Unsubscription uses the host's
 * retirement policy for any dispatch already in progress.
 */
class FDelegateHandle
{
public:
	/// Represents a disconnected subscription.
	FDelegateHandle() = default;
	/// Requests unsubscription if this handle still owns a token.
	~FDelegateHandle()
	{
		Reset();
	}
	/// Initializes a delegate handle for the native author SDK.
	FDelegateHandle(const FDelegateHandle&) = delete;
	/** @brief Assigns the state of another delegate handle.
	 * @return Reference to the operator.
	 */
	FDelegateHandle& operator=(const FDelegateHandle&) = delete;
	/** @brief Initializes a delegate handle for the native author SDK.
	 * @param Other Other supplied for the current operation.
	 */
	FDelegateHandle(FDelegateHandle&& Other) noexcept : World(Other.World), Token(std::exchange(Other.Token, 0))
	{
	}
	/** @brief Assigns the state of another delegate handle.
	 * @param Other Other supplied for the current operation.
	 * @return Reference to the operator.
	 */
	FDelegateHandle& operator=(FDelegateHandle&& Other) noexcept
	{
		if (this != &Other)
		{
			Reset();
			World = Other.World;
			Token = std::exchange(Other.Token, 0);
		}
		return *this;
	}

	/// Requests removal using the host's dispatch-safe rules.
	void Reset() noexcept
	{
		if (Token)
		{
			World.Host->Unregister(World.Session, std::exchange(Token, 0));
		}
	}

public:
	/** @brief Initializes a delegate handle for the native author SDK.
	 * @param InWorld In world supplied for the current operation.
	 * @param InToken In token supplied for the current operation.
	 */
	FDelegateHandle(FWorldBinding InWorld, uint64 InToken) : World(InWorld), Token(InToken)
	{
	}

private:
	/// World whose extension or API state is being accessed.
	FWorldBinding World;
	/// Records the token selected for the delegate handle.
	uint64 Token = 0;
};

/** @brief Subscribes a Mod-owned receiver to the generated Event channel.
 * @pre Receiver belongs to the active, open World.
 * @return A move-only handle that controls the subscription lifetime.
 * @param Receiver Receiver supplied for the current operation.
 * @tparam T Value type carried or operated on by this template.
 * @tparam Method Method type or value selected by the caller.
 * @tparam Channel Channel type or value selected by the caller.
 */
template <class T, auto Method, class Channel> FDelegateHandle BindDelegate(T& Receiver)
{
	static_assert(std::is_invocable_r_v<void, decltype(Method), T&>);
	const auto Binding = CurrentWorld();
	auto* World = FWorld::Find(Binding.Session);
	if (!World || World->bClosing || World->Get(Receiver.GetObjectId()).get() != &Receiver ||
	    World->DelegateId == std::numeric_limits<uint64>::max())
	{
		throw FError{UMF_ExtensionScope};
	}
	const auto Key = "Delegate_" + std::to_string(++World->DelegateId);
	const UMF_ExtensionRegistrationV0 Registration{sizeof(UMF_ExtensionRegistrationV0),
	                                               UMF_ExtensionEvent,
	                                               UMF_ExtensionObserve,
	                                               0,
	                                               Channel::Id,
	                                               Channel::Signature,
	                                               Key.c_str(),
	                                               Receiver.GetObjectId(),
	                                               &InvokeExtension<T, Method, Channel, UMF_ExtensionEvent>,
	                                               nullptr,
	                                               nullptr,
	                                               0,
	                                               0,
	                                               nullptr};
	uint64 Token = 0;
	Check(Binding.Host->Register(Binding.Session, &Registration, &Token));
	return FDelegateHandle(Binding, Token);
}

/** @brief Notifies persistent Mod instances that this World plan is ready.
 * @param Id Session token for the ready World.
 * @return Native status for the notification.
 */
inline uint32 UMF_EXTENSION_CALL NotifyWorldReady(uint64 Id)
{
	auto* World = FWorld::Find(Id);
	if (!World || !World->GameInstance || !World->bLoaded || World->bClosing)
	{
		return UMF_ExtensionExpired;
	}
	if (World->bReady)
	{
		return UMF_ExtensionInvalid;
	}
	World->bReady = true;
	try
	{
		for (const auto& Object : World->GameInstance->Roots)
		{
			if (auto* Instance = dynamic_cast<UModInstance*>(Object.get()))
			{
				const FCallFrame Frame(*Instance, World->Binding);
				Instance->OnModWorldReady();
			}
		}
		return UMF_ExtensionOk;
	}
	catch (...)
	{
		return UMF_ExtensionCallbackFailed;
	}
}

/** @brief Clears the strong references in the native author SDK.
 * @param Object Object supplied for the current operation.
 */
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
		throw FError{UMF_ExtensionExpired};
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

/** @brief Releases the world for the native author SDK.
 * @param Id Identifier used to select the ID.
 * @return Void UMF extension call result for close world.
 */
inline void UMF_EXTENSION_CALL CloseWorld(uint64 Id)
{
	auto* World = FWorld::Find(Id);
	if (!World || World->bClosing)
	{
		return;
	}
	World->bClosing = true;
	if (World->bLoaded)
	{
		const auto& Roots = World->GameInstance ? World->GameInstance->Roots : World->Roots;
		for (auto Entry = Roots.rbegin(); Entry != Roots.rend(); ++Entry)
		{
			if (auto* Instance = dynamic_cast<UModInstance*>(Entry->get()))
			{
				const FCallFrame Frame(*Instance, World->Binding);
				try
				{
					if (World->GameInstance)
					{
						Instance->OnModWorldClosing();
					}
					else
					{
						Instance->OnModBeforeUnload();
					}
				}
				catch (...)
				{
				}
			}
		}
	}
	for (const auto& [ObjectId, Reference] : World->Objects)
	{
		if (const auto Object = Reference.lock())
		{
			ClearStrongReferences(*Object);
		}
	}
	FWorld::Sessions.erase(Id);
}

/** @brief Writes the reflection value used by the native author SDK.
 * @param World World whose extension or API state is being accessed.
 * @param Out Destination for the bytes.
 * @param Value Mod value supplied to the native author SDK.
 */
inline void WriteReflectionValue(const FWorld& World, Archive::FBytes& Out, const FModValue& Value)
{
	using namespace Archive;
	WriteNumber(Out, static_cast<uint8>(Value.index()));
	if (Value.index() <= ValueKind<FString>())
	{
		Append(Out, WriteValue(Value));
		return;
	}
	const auto Target = std::holds_alternative<TStrongObjectPtr<UObject>>(Value)
	                        ? std::get<TStrongObjectPtr<UObject>>(Value)
	                        : std::get<TWeakObjectPtr<UObject>>(Value).lock();
	const auto Id = Target ? Target->GetObjectId() : 0;
	if (Target && (!Id || World.Get(Id) != Target))
	{
		throw FError{UMF_ExtensionScope};
	}
	WriteNumber(Out, Id);
}

/** @brief Reads the reflection value used by the native author SDK.
 * @param World World whose extension or API state is being accessed.
 * @param Input Reader supplied to the native author SDK.
 * @return Mod value result for reflection value.
 */
inline FModValue ReadReflectionValue(const FWorld& World, Archive::FReader& Input)
{
	const uint8 Kind = Input.Number<uint8>();
	if (Kind == 0)
	{
		return {};
	}
	if (Kind <= ValueKind<FString>())
	{
		return Archive::ReadValue(Kind, Input);
	}
	if (Kind == ValueKind<TStrongObjectPtr<UObject>>() || Kind == ValueKind<TWeakObjectPtr<UObject>>())
	{
		const auto Id = Input.Number<uint64>();
		auto Target = Id ? World.Get(Id) : nullptr;
		if (Id && !Target)
		{
			throw FError{UMF_ExtensionUnavailable};
		}
		if (Kind == ValueKind<TStrongObjectPtr<UObject>>())
		{
			return Target;
		}
		return TWeakObjectPtr<UObject>(Target);
	}
	throw FError{UMF_ExtensionInvalid};
}

/** @brief Describes the type for the native author SDK.
 * @param Class Class supplied for the current operation.
 * @param Output Destination for the bytes.
 */
inline void DescribeType(const UClass& Class, Archive::FBytes& Output)
{
	using namespace Archive;
	WriteString(Output, Class.GetName());
	const auto* Super = Class.GetSuperStruct();
	WriteString(Output, Super ? Super->GetName() : FStringView{});
	WriteNumber(Output, static_cast<uint32>(Class.GetProperties().size()));
	for (const auto& Field : Class.GetProperties())
	{
		WriteString(Output, Field.Name);
		WriteNumber(Output, static_cast<uint8>(Field.Flags));
		WriteNumber(Output, Field.ValueKind);
	}
	WriteNumber(Output, static_cast<uint32>(Class.GetFunctions().size()));
	for (const auto& Function : Class.GetFunctions())
	{
		WriteString(Output, Function.Name);
		WriteNumber(Output, static_cast<uint32>(Function.Parameters.size()));
		Append(Output, Function.Parameters);
		WriteNumber(Output, Function.ResultKind);
	}
}

/** @brief Returns the reflect world associated with the native author SDK.
 * @param Id Identifier used to select the ID.
 * @param Request Inputs already selected for this operation.
 * @param Reply Reply supplied for the current operation.
 * @return Uint 32 UMF extension call result for reflect world.
 */
inline uint32 UMF_EXTENSION_CALL ReflectWorld(uint64 Id, const UMF_NativeReflectionRequestV0* Request,
                                              UMF_NativeReflectionReplyV0* Reply)
{
	using namespace Archive;
	if (!Request || !Reply || Request->StructSize != sizeof(*Request) || Reply->StructSize != sizeof(*Reply) ||
	    Request->Operation > UMF_NativeRestoreObject || Request->Name.Size > 128 ||
	    (Request->Name.Size && !Request->Name.Data) || Request->DataSize > Limit ||
	    (Request->DataSize && !Request->Data) || Reply->Capacity > Limit || (Reply->Capacity && !Reply->Data) ||
	    Reply->Reserved || Request->Flags > static_cast<uint32>(EModArchive::SaveGame))
	{
		return UMF_ExtensionInvalid;
	}
	Reply->Size = 0;
	auto* World = FWorld::Find(Id);
	if (!World || !World->bLoaded || World->bClosing)
	{
		return UMF_ExtensionExpired;
	}
	try
	{
		FBytes Output;
		const FStringView Name(Request->Name.Data ? Request->Name.Data : "", Request->Name.Size);
		const std::span<const uint8> Data(Request->Data, Request->DataSize);
		const auto Operation = Request->Operation;
		const auto Object = World->Get(Request->Object);
		if (Operation == UMF_NativeListObjects)
		{
			std::vector<TStrongObjectPtr<UObject>> Live;
			World->VisitObjects([&Live](uint64, TStrongObjectPtr<UObject> Object)
			                    { Live.push_back(std::move(Object)); });
			WriteNumber(Output, static_cast<uint32>(Live.size()));
			for (const auto& Entry : Live)
			{
				WriteNumber(Output, Entry->GetObjectId());
				WriteString(Output, Entry->GetClass().GetName());
			}
		}
		else if (Operation == UMF_NativeDescribeType)
		{
			const UClass* Class = Object ? &Object->GetClass() : nullptr;
			if (!Request->Object)
			{
				const auto Found = World->Classes.find(Name);
				Class = Found == World->Classes.end() ? nullptr : Found->second;
			}
			if (!Class || Class->IsGameView())
			{
				return UMF_ExtensionUnknown;
			}
			DescribeType(*Class, Output);
		}
		else
		{
			if (!Object || Object->GetClass().IsGameView())
			{
				return UMF_ExtensionUnavailable;
			}
			const FCallFrame Frame(*Object, World->Binding);
			const auto& Class = Object->GetClass();
			FReader Input(Data);
			switch (Operation)
			{
			case UMF_NativeReadProperty:
			case UMF_NativeWriteProperty:
			{
				const auto* Field = Class.FindProperty(Name);
				if (!Field)
				{
					return UMF_ExtensionUnknown;
				}
				if (Operation == UMF_NativeReadProperty)
				{
					WriteReflectionValue(*World, Output, Field->Read(*Object));
				}
				else
				{
					auto Value = ReadReflectionValue(*World, Input);
					if (!Input.Empty() || !Field->Write(*Object, std::move(Value)))
					{
						return UMF_ExtensionInvalid;
					}
				}
				break;
			}
			case UMF_NativeInvokeFunction:
			{
				const auto* Function = Class.FindFunction(Name);
				if (!Function)
				{
					return UMF_ExtensionUnknown;
				}
				const auto Count = Input.Number<uint32>();
				if (Count != Function->Parameters.size() || Count > 64)
				{
					return UMF_ExtensionInvalid;
				}
				std::vector<FModValue> Values;
				for (uint32 Index = 0; Index < Count; ++Index)
				{
					Values.push_back(ReadReflectionValue(*World, Input));
				}
				if (!Input.Empty())
				{
					return UMF_ExtensionInvalid;
				}
				WriteReflectionValue(*World, Output, Function->Invoke(*Object, Values));
				break;
			}
			case UMF_NativeSaveObject:
				Output = Serialize(*Object, static_cast<EModArchive>(Request->Flags));
				break;
			case UMF_NativeRestoreObject:
				Deserialize(*Object, Data, static_cast<EModArchive>(Request->Flags));
				break;
			default:
				return UMF_ExtensionInvalid;
			}
		}
		if (Output.size() > Reply->Capacity)
		{
			return UMF_ExtensionInvalid;
		}
		if (!Output.empty())
		{
			std::memcpy(Reply->Data, Output.data(), Output.size());
		}
		Reply->Size = static_cast<uint32>(Output.size());
		return UMF_ExtensionOk;
	}
	catch (const FError& Error)
	{
		return Error.Code <= UMF_ExtensionCallbackFailed ? Error.Code : UMF_ExtensionCallbackFailed;
	}
	catch (...)
	{
		return UMF_ExtensionCallbackFailed;
	}
}

/// Resolves a native host query symbol by module and symbol name.
using FHostQueryResolver = decltype(UMF_ExtensionHostV0::FindHostQuery);

/// Connects the Mod's generated client tables to native host queries.
using FConnectHost = uint32 (*)(FHostQueryResolver);

/** @brief Registers a World session with the native SDK host.
 * @param Host Host callbacks and negotiated ABI layout.
 * @param Session Host token allocated for this World session.
 * @param Out Receives the World session and its callbacks.
 * @param Connect Connects the Mod to the host's query resolver.
 * @param GameInstance Borrowed parent GameInstance session.
 * @tparam T Mod classes to register in this World.
 * @validation Checks the ABI layout, session token, and required callbacks.
 * @return Native status for the registration.
 */
template <class... T>
uint32 RegisterWorld(const UMF_ExtensionHostV0* Host, uint64 Session, UMF_ExtensionSessionV0* Out, FConnectHost Connect,
                     FWorld& GameInstance)
{
	if (!Host || Host->StructSize != sizeof(*Host) || Host->Version != UMF_NATIVE_SDK_ABI_VERSION || !Host->Register ||
	    !Host->Unregister || !Host->Next || !Host->FindHostQuery || !Host->Log || !Host->ResolveObject ||
	    !Host->Reference || !Host->ObjectPath || !Connect || !Session || !Out || Out->StructSize != sizeof(*Out) ||
	    Out->Version != UMF_NATIVE_SDK_ABI_VERSION)
	{
		return UMF_ExtensionSignature;
	}
	try
	{
		if (Connect(Host->FindHostQuery) != 0)
		{
			return UMF_ExtensionSignature;
		}
		auto World = std::make_unique<FWorld>(FWorldBinding{Host, Session}, &GameInstance);
		const auto [Entry, Added] = FWorld::Sessions.try_emplace(Session, std::move(World));
		if (!Added)
		{
			return UMF_ExtensionConflict;
		}
		*Out = {sizeof(*Out), UMF_NATIVE_SDK_ABI_VERSION, Session, &CloseWorld, &NotifyWorldReady, &ReflectWorld};
		(Entry->second->AddClass<T, T...>(), ...);
		Entry->second->bLoaded = true;
		return UMF_ExtensionOk;
	}
	catch (const FError& Error)
	{
		return Error.Code <= UMF_ExtensionCallbackFailed ? Error.Code : UMF_ExtensionCallbackFailed;
	}
	catch (...)
	{
		return UMF_ExtensionCallbackFailed;
	}
}

/** @brief Registers a World under an active game-instance session.
 * @param User Host token that identifies the parent game instance.
 * @param Host Host callbacks and negotiated ABI layout for the World.
 * @param Session Host token allocated for the World.
 * @param Out Receives the World session and its callbacks.
 * @tparam Connect Function that connects the Mod to the host query resolver.
 * @tparam T Mod classes to register in the World.
 * @validation Checks the parent session and delegates World validation
 * to RegisterWorld.
 * @return Native status for the registration.
 */
template <FConnectHost Connect, class... T>
uint32_t UMF_EXTENSION_CALL RegisterGameInstanceWorld(uint64_t User, const UMF_ExtensionHostV0* Host, uint64_t Session,
                                                      UMF_ExtensionSessionV0* Out)
{
	auto* GameInstance = FWorld::Find(User);
	if (!GameInstance || !GameInstance->Binding.GameInstanceHost || !GameInstance->bLoaded || GameInstance->bClosing)
	{
		return UMF_ExtensionExpired;
	}
	return RegisterWorld<T...>(Host, Session, Out, Connect, *GameInstance);
}

/** @brief Opens a game-instance session and publishes its callbacks.
 * @param Host Host callbacks and negotiated ABI layout for the game instance.
 * @param Session Host token allocated for the game instance.
 * @param Out Receives the game-instance session and its callbacks.
 * @tparam Connect Function used to connect the Mod to host queries.
 * @tparam T Mod classes that may register in the game instance or its Worlds.
 * @validation Checks the ABI layout, session token, and log callback.
 * @return Native status for the game-instance session.
 */
template <FConnectHost Connect, class... T>
uint32 OpenGameInstance(const UMF_GameInstanceHostV0* Host, uint64 Session, UMF_GameInstanceSessionV0* Out)
{
	if (!Host || Host->StructSize != sizeof(*Host) || Host->Version != UMF_GAME_INSTANCE_ABI_VERSION || !Host->Log ||
	    !Session || !Out || Out->StructSize != sizeof(*Out) || Out->Version != UMF_GAME_INSTANCE_ABI_VERSION)
	{
		return UMF_ExtensionSignature;
	}
	try
	{
		auto Instance = std::make_unique<FWorld>(FWorldBinding{nullptr, Session, Host});
		const auto [Entry, Added] = FWorld::Sessions.try_emplace(Session, std::move(Instance));
		if (!Added)
		{
			return UMF_ExtensionConflict;
		}
		*Out = {sizeof(*Out), UMF_GAME_INSTANCE_ABI_VERSION, Session, &RegisterGameInstanceWorld<Connect, T...>,
		        &CloseWorld};
		auto& GameInstance = *Entry->second;
		(GameInstance.AddClass<T, T...>(), ...);
		GameInstance.bLoaded = true;
		for (const auto& Object : GameInstance.Roots)
		{
			if (auto* Mod = dynamic_cast<UModInstance*>(Object.get()))
			{
				const FCallFrame Frame(*Mod, GameInstance.Binding);
				Mod->OnModLoadCompleted();
			}
		}
		return UMF_ExtensionOk;
	}
	catch (const FError& Error)
	{
		return Error.Code <= UMF_ExtensionCallbackFailed ? Error.Code : UMF_ExtensionCallbackFailed;
	}
	catch (...)
	{
		return UMF_ExtensionCallbackFailed;
	}
}
} // namespace Mod::Native
