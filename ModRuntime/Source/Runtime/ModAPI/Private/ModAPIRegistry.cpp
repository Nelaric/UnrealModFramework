// Copyright (c) 2026 Nelaric Contributors
#include "ModAPIRegistry.h"

#include "ModAPIHost.h"
#include "ModExtensionWorld.h"
#include "ModAPINative.h"

#include "Components/ActorComponent.h"
#include "Containers/StringConv.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/ObjectKey.h"

#include <cstring>

namespace Mod::API
{
struct FRegistrationState
{
	bool bActive = true;
};

struct FScopeState
{
	bool bActive = true;
	EScope Kind = EScope::World;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<ULocalPlayer> Player;
	TSharedPtr<FScopeState> Parent;
	TWeakPtr<FRegistryState> Registry;
};

struct FCallerState
{
	bool bActive = true;
	TSharedPtr<FScopeState> Scope;
	// An unset restriction allows the caller to use its published views.
	TOptional<TSet<FName>> Permissions;
	TWeakPtr<FRegistryState> Registry;
};

struct FTypeState : FRegistrationState
{
	FTypeDescriptor Descriptor;
	TSet<FName> ExportIds;
	TMap<FObjectKey, TArray<TSharedPtr<const FBlueprintCall>>> BlueprintCalls;
};

struct FProviderState : FRegistrationState
{
	FName Service;
	bool bAllowBeforeBeginPlay = false;
	TWeakPtr<FModExtensionWorld> ExtensionWorld;
	bool bManagedService = false;
	TSharedPtr<FScopeState> Scope;
	TSharedPtr<FTypeState> Type;
	TWeakObjectPtr<UObject> Object;
};

struct FRegistryState
{
	bool bActive = true;
	TMap<FName, TSharedPtr<FTypeState>> Types;
	TArray<TSharedPtr<FProviderState>> Providers;
	TArray<TSharedPtr<FScopeState>> Scopes;
	FDelegateHandle CleanupHandle;
};

struct FBindingState
{
	TSharedPtr<FRegistryState> Registry;
	TSharedPtr<FCallerState> Caller;
	TSharedPtr<FScopeState> Scope;
	TSharedPtr<FTypeState> Type;
	TSharedPtr<FProviderState> Provider;
	TWeakObjectPtr<UObject> Object;
	bool bReadOnly = false;
	bool bBorrowed = false;
	bool bWorldOwned = false;
	TWeakPtr<const uint8> BorrowLifetime;
};

namespace
{
struct FNativeState
{
	TSharedPtr<FRegistryState> Registry;
	TSharedPtr<FCallerState> Caller;
	uint64 Scope = 0;
	TMap<uint64, FObjectBinding> Objects;
	TMap<FName, FObjectBinding> Providers;
};

TMap<uint64, FNativeState> NativeContexts;
TMap<TPair<FString, FString>, void*>& GetNativeQueries()
{
	// Generated registrations can be destroyed after ordinary static storage.
	static auto* Queries = new TMap<TPair<FString, FString>, void*>();
	return *Queries;
}
uint64 NextNativeToken = 1;

uint64 AllocateNativeToken()
{
	// Tokens are never recycled, including across registry lifetimes.
	return NextNativeToken == MAX_uint64 ? 0 : NextNativeToken++;
}

bool ScopeAlive(const TSharedPtr<FScopeState>& Scope)
{
	return Scope && Scope->bActive && Scope->World.IsValid() &&
	       (Scope->Kind == EScope::World || (Scope->Player.IsValid() && ScopeAlive(Scope->Parent)));
}

bool OwnsScope(const TSharedPtr<FRegistryState>& Registry, const TSharedPtr<FScopeState>& Scope)
{
	return Registry && Registry->bActive && ScopeAlive(Scope) && Scope->Registry.Pin() == Registry;
}

bool CallerAlive(const TSharedPtr<FRegistryState>& Registry, const TSharedPtr<FCallerState>& Caller)
{
	return Caller && Caller->bActive && Caller->Registry.Pin() == Registry && OwnsScope(Registry, Caller->Scope);
}

void PruneNativeContexts()
{
	for (auto It = NativeContexts.CreateIterator(); It; ++It)
	{
		if (!CallerAlive(It.Value().Registry, It.Value().Caller))
		{
			It.RemoveCurrent();
		}
	}
}

FNativeState* FindNativeContext(uint64 Context)
{
	FNativeState* Entry = NativeContexts.Find(Context);
	if (Entry && !CallerAlive(Entry->Registry, Entry->Caller))
	{
		NativeContexts.Remove(Context);
		return nullptr;
	}
	return Entry;
}

EError CheckObject(UObject* Object, const TSharedPtr<FScopeState>& Scope, bool bAllowWorldless,
                   bool bAllowBeforeBeginPlay = false)
{
	if (!IsValid(Object))
	{
		return EError::ObjectUnavailable;
	}
	if (Scope->Kind == EScope::Player)
	{
		ULocalPlayer* Player = Scope->Player.Get();
		APlayerController* Controller = Player ? Player->GetPlayerController(Scope->World.Get()) : nullptr;
		if (!IsValid(Controller))
		{
			return EError::ObjectUnavailable;
		}
		if (Object->GetTypedOuter<ULocalPlayer>() != Player || Controller->GetWorld() != Scope->World.Get())
		{
			return EError::ScopeMismatch;
		}
	}
	else if (const UWorld* World = Object->GetWorld();
	         World != Scope->World.Get() &&
	         !(bAllowWorldless && !World && !Object->IsA<AActor>() && !Object->IsA<UActorComponent>()))
	{
		return EError::ScopeMismatch;
	}
	if (const AActor* Actor = Cast<AActor>(Object);
	    Actor && (Actor->IsActorBeingDestroyed() || (!bAllowBeforeBeginPlay && !Actor->HasActorBegunPlay())))
	{
		return EError::ObjectUnavailable;
	}
	return EError::None;
}

EError CheckBinding(const TSharedPtr<FBindingState>& Binding)
{
	if (!IsInGameThread())
	{
		return EError::WrongThread;
	}
	if (!Binding || !Binding->Registry->bActive || !CallerAlive(Binding->Registry, Binding->Caller) ||
	    !OwnsScope(Binding->Registry, Binding->Scope) || !Binding->Type->bActive ||
	    (Binding->Provider && !Binding->Provider->bActive) ||
	    (Binding->bBorrowed && !Binding->BorrowLifetime.IsValid()))
	{
		return EError::BindingExpired;
	}
	if (Binding->Scope->World != Binding->Caller->Scope->World ||
	    (Binding->Scope->Kind == EScope::Player && Binding->Scope != Binding->Caller->Scope))
	{
		return EError::ScopeMismatch;
	}
	if (!Binding->Object.IsValid() ||
	    (Binding->Type->Descriptor.Class && !Binding->Object->IsA(Binding->Type->Descriptor.Class)))
	{
		return EError::ObjectUnavailable;
	}
	const bool bWorldOuter = Binding->bWorldOwned && Binding->Scope->Kind == EScope::World &&
	                         Binding->Object->GetOuter() == Binding->Scope->World.Get();
	return CheckObject(Binding->Object.Get(), Binding->Scope, Binding->Type->Descriptor.bAllowWorldless || bWorldOuter,
	                   Binding->Provider && Binding->Provider->bAllowBeforeBeginPlay &&
	                       Binding->Provider->Object == Binding->Object && !Binding->Scope->World->HasBegunPlay());
}

using FBlueprintCalls = TArray<TSharedPtr<const FBlueprintCall>>;

TModResult<const FBlueprintCalls*> BindBlueprintCalls(FTypeState& Type, UClass& Class)
{
	using FResult = TModResult<const FBlueprintCalls*>;
	if (Type.Descriptor.BlueprintFunctions.IsEmpty())
	{
		const auto& Blueprint = Type.Descriptor.BlueprintClass;
		if (!Blueprint.IsNull())
		{
			const UClass* Declaring = Blueprint.ResolveClass();
			if (!Declaring || !Class.IsChildOf(Declaring))
			{
				return FResult::Failure(EError::ObjectUnavailable);
			}
		}
		return FResult::Success(nullptr);
	}
	const FObjectKey Key(&Class);
	if (const auto* Existing = Type.BlueprintCalls.Find(Key); Existing && (*Existing)[0]->IsCurrent())
	{
		return FResult::Success(Existing);
	}
	UClass* Declaring = Type.Descriptor.BlueprintClass.ResolveClass();
	if (!Declaring || !Class.IsChildOf(Declaring))
	{
		return FResult::Failure(EError::SignatureMismatch);
	}
	FBlueprintCalls Calls;
	for (const auto& Function : Type.Descriptor.BlueprintFunctions)
	{
		auto Call = FBlueprintCall::Bind(*Declaring, Class, Function);
		if (!Call.IsSuccess())
		{
			return FResult::Failure(Call.GetError());
		}
		Calls.Add(MoveTemp(Call.GetValue()));
	}
	for (auto It = Type.BlueprintCalls.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr() || !It.Value()[0]->IsCurrent())
		{
			It.RemoveCurrent();
		}
	}
	return FResult::Success(&Type.BlueprintCalls.Add(Key, MoveTemp(Calls)));
}

TSharedPtr<FBindingState> MakeBinding(const TSharedPtr<FRegistryState>& Registry,
                                      const TSharedPtr<FCallerState>& Caller, const TSharedPtr<FScopeState>& Scope,
                                      const TSharedPtr<FTypeState>& Type, UObject* Object)
{
	TSharedPtr<FBindingState> Result = MakeShared<FBindingState>();
	Result->Registry = Registry;
	Result->Caller = Caller;
	Result->Scope = Scope;
	Result->Type = Type;
	Result->Object = Object;
	return Result;
}
} // namespace

FRegistration::~FRegistration()
{
	Reset();
}

FRegistration::FRegistration(FRegistration&& Other) noexcept : State(MoveTemp(Other.State))
{
}

FRegistration& FRegistration::operator=(FRegistration&& Other) noexcept
{
	if (this != &Other)
	{
		Reset();
		State = MoveTemp(Other.State);
	}
	return *this;
}

void FRegistration::Reset()
{
	if (State)
	{
		check(IsInGameThread());
		State->bActive = false;
		State.Reset();
	}
}

FGeneratedHostRegistration* FGeneratedHostRegistration::First = nullptr;

FGeneratedHostRegistration::FGeneratedHostRegistration(FRegister InRegister, const TCHAR* InModule,
                                                       const TCHAR* InExportHash)
    : Next(First), Register(InRegister), Module(InModule), ExportHash(InExportHash)
{
	First = this;
}

FGeneratedHostRegistration::~FGeneratedHostRegistration()
{
	auto** Link = &First;
	while (*Link != this)
	{
		Link = &(*Link)->Next;
	}
	*Link = Next;
	if (Module && IsInGameThread())
	{
		FNativeAccess::ForgetHostQueries(Module);
	}
	for (const auto& Type : ActiveTypes)
	{
		if (const auto State = Type.Pin(); State && State->bActive)
		{
			check(IsInGameThread());
			State->bActive = false;
		}
	}
}

void FGeneratedHostRegistration::DescribeContracts(TArray<FString>& Digests)
{
	check(IsInGameThread());
	for (const auto* Host = First; Host; Host = Host->Next)
	{
		if (Host->ExportHash)
		{
			Digests.AddUnique(Host->ExportHash);
		}
	}
}

TModResult<TArray<FRegistration>> FGeneratedHostRegistration::RegisterAll(FRegistry& Registry)
{
	TArray<FRegistration> Registrations;
	for (auto* Host = First; Host; Host = Host->Next)
	{
		auto Result = TModResult<TArray<FRegistration>>::Failure(EError::NotRegistered);
		Host->Register(Registry, Result);
		if (!Result.IsSuccess())
		{
			return Result;
		}
		Host->ActiveTypes.RemoveAll([](const auto& Type) { return !Type.IsValid(); });
		for (const FRegistration& Registration : Result.GetValue())
		{
			Host->ActiveTypes.Add(Registration.State);
		}
		Registrations.Append(MoveTemp(Result.GetValue()));
	}
	return TModResult<TArray<FRegistration>>::Success(MoveTemp(Registrations));
}

FRegistry::FRegistry() : State(MakeShared<FRegistryState>())
{
	check(IsInGameThread());
	const TWeakPtr<FRegistryState> WeakState = State;
	State->CleanupHandle = FWorldDelegates::OnWorldCleanup.AddLambda(
	    [WeakState](UWorld* World, bool, bool)
	    {
		    if (const TSharedPtr<FRegistryState> Pinned = WeakState.Pin())
		    {
			    for (const TSharedPtr<FScopeState>& Scope : Pinned->Scopes)
			    {
				    if (Scope->World.Get() == World)
				    {
					    Scope->bActive = false;
				    }
			    }
			    PruneNativeContexts();
		    }
	    });
}

FRegistry::~FRegistry()
{
	check(IsInGameThread());
	State->bActive = false;
	PruneNativeContexts();
	FWorldDelegates::OnWorldCleanup.Remove(State->CleanupHandle);
}

TModResult<FRegistration> FRegistry::RegisterType(FTypeDescriptor Descriptor)
{
	if (!IsInGameThread())
	{
		return TModResult<FRegistration>::Failure(EError::WrongThread);
	}
	const TSharedPtr<FTypeState>* Existing = State->Types.Find(Descriptor.TypeId);
	const bool bBlueprint = !Descriptor.BlueprintClass.IsNull();
	if (Descriptor.TypeId.IsNone() || (!Descriptor.Class && !bBlueprint) ||
	    (bBlueprint && (Descriptor.Class || Descriptor.BlueprintFunctions.Num() != Descriptor.APIs.Num() ||
	                    Descriptor.Scope != EScope::World)) ||
	    !Descriptor.Calls || Descriptor.Signature.IsEmpty() || (Existing && (*Existing)->bActive))
	{
		return TModResult<FRegistration>::Failure(EError::InvalidArgument);
	}
	TSharedPtr<FTypeState> Type = MakeShared<FTypeState>();
	for (const FAPIDescriptor& API : Descriptor.APIs)
	{
		const FName Id(API.ExportId);
		if (Id.IsNone() || Type->ExportIds.Contains(Id))
		{
			return TModResult<FRegistration>::Failure(EError::InvalidArgument);
		}
		for (const auto& Pair : State->Types)
		{
			if (Pair.Value->bActive && Pair.Value->ExportIds.Contains(Id))
			{
				return TModResult<FRegistration>::Failure(EError::InvalidArgument);
			}
		}
		Type->ExportIds.Add(Id);
	}
	Type->Descriptor = MoveTemp(Descriptor);
	State->Types.Add(Type->Descriptor.TypeId, Type);
	FRegistration Registration;
	Registration.State = Type;
	return TModResult<FRegistration>::Success(MoveTemp(Registration));
}

TModResult<FScope> FRegistry::OpenWorldScope(UWorld* World)
{
	if (!IsInGameThread())
	{
		return TModResult<FScope>::Failure(EError::WrongThread);
	}
	if (!IsValid(World))
	{
		return TModResult<FScope>::Failure(EError::InvalidArgument);
	}
	State->Scopes.RemoveAll([](const auto& Scope) { return !ScopeAlive(Scope); });
	for (const auto& Scope : State->Scopes)
	{
		if (Scope->Kind == EScope::World && Scope->World.Get() == World)
		{
			return TModResult<FScope>::Failure(EError::InvalidArgument);
		}
	}
	FScope Result;
	Result.State = MakeShared<FScopeState>();
	Result.State->World = World;
	Result.State->Registry = State;
	State->Scopes.Add(Result.State);
	return TModResult<FScope>::Success(MoveTemp(Result));
}

TModResult<FScope> FRegistry::OpenPlayerScope(ULocalPlayer* Player, const FScope& WorldScope)
{
	if (!IsInGameThread())
	{
		return TModResult<FScope>::Failure(EError::WrongThread);
	}
	if (!OwnsScope(State, WorldScope.State) || WorldScope.State->Kind != EScope::World || !IsValid(Player))
	{
		return TModResult<FScope>::Failure(EError::ScopeMismatch);
	}
	for (const auto& Scope : State->Scopes)
	{
		if (ScopeAlive(Scope) && Scope->Kind == EScope::Player && Scope->Player.Get() == Player &&
		    Scope->Parent == WorldScope.State)
		{
			return TModResult<FScope>::Failure(EError::InvalidArgument);
		}
	}
	FScope Result;
	Result.State = MakeShared<FScopeState>();
	Result.State->Kind = EScope::Player;
	Result.State->World = WorldScope.State->World;
	Result.State->Player = Player;
	Result.State->Parent = WorldScope.State;
	Result.State->Registry = State;
	State->Scopes.Add(Result.State);
	return TModResult<FScope>::Success(MoveTemp(Result));
}

TModResult<void> FRegistry::CloseScope(const FScope& Scope)
{
	if (!IsInGameThread())
	{
		return TModResult<void>::Failure(EError::WrongThread);
	}
	if (!Scope.State || Scope.State->Registry.Pin() != State)
	{
		return TModResult<void>::Failure(EError::InvalidArgument);
	}
	Scope.State->bActive = false;
	PruneNativeContexts();
	return TModResult<void>::Success();
}

TModResult<FCaller> FRegistry::CreateCaller(const FScope& Scope, TSet<FName> Permissions)
{
	return CreateCallerWithPermissions(Scope, TOptional<TSet<FName>>(MoveTemp(Permissions)));
}

TModResult<FCaller> FRegistry::CreateCallerWithPermissions(const FScope& Scope, TOptional<TSet<FName>> Permissions)
{
	if (!IsInGameThread())
	{
		return TModResult<FCaller>::Failure(EError::WrongThread);
	}
	if (!OwnsScope(State, Scope.State))
	{
		return TModResult<FCaller>::Failure(EError::BindingExpired);
	}
	FCaller Caller;
	Caller.State = MakeShared<FCallerState>();
	Caller.State->Scope = Scope.State;
	Caller.State->Permissions = MoveTemp(Permissions);
	Caller.State->Registry = State;
	return TModResult<FCaller>::Success(MoveTemp(Caller));
}

TModResult<void> FRegistry::RevokeCaller(const FCaller& Caller)
{
	if (!IsInGameThread())
	{
		return TModResult<void>::Failure(EError::WrongThread);
	}
	if (!Caller.State || Caller.State->Registry.Pin() != State)
	{
		return TModResult<void>::Failure(EError::InvalidArgument);
	}
	Caller.State->bActive = false;
	PruneNativeContexts();
	return TModResult<void>::Success();
}

TModResult<FRegistration> FRegistry::RegisterProvider(FName TypeId, const FScope& Scope, UObject* Instance)
{
	return RegisterProvider(NAME_None, TypeId, nullptr, Scope, Instance);
}

TModResult<FRegistration> FRegistry::RegisterService(FName Service, FName TypeId, const TCHAR* Signature,
                                                     const FScope& Scope, UObject* Instance,
                                                     TWeakPtr<FModExtensionWorld> World)
{
	if (Service.IsNone() || !Signature)
	{
		return TModResult<FRegistration>::Failure(EError::InvalidArgument);
	}
	return RegisterProvider(Service, TypeId, Signature, Scope, Instance, false, MoveTemp(World));
}

TModResult<FRegistration> FRegistry::RegisterStagedService(FName Service, FName TypeId, const TCHAR* Signature,
                                                           const FScope& Scope, UObject* Instance,
                                                           TWeakPtr<FModExtensionWorld> World)
{
	if (Service.IsNone() || !Signature)
	{
		return TModResult<FRegistration>::Failure(EError::InvalidArgument);
	}
	return RegisterProvider(Service, TypeId, Signature, Scope, Instance, true, MoveTemp(World));
}

bool FRegistry::HasServiceType(FName TypeId, const TCHAR* Signature) const
{
	const auto* Type = State->Types.Find(TypeId);
	return Type && (*Type)->bActive && (*Type)->Descriptor.Scope == EScope::World &&
	       (*Type)->Descriptor.Signature == Signature;
}

TModResult<FRegistration> FRegistry::RegisterProvider(FName Service, FName TypeId, const TCHAR* Signature,
                                                      const FScope& Scope, UObject* Instance,
                                                      bool bAllowBeforeBeginPlay, TWeakPtr<FModExtensionWorld> World)
{
	if (!IsInGameThread())
	{
		return TModResult<FRegistration>::Failure(EError::WrongThread);
	}
	const TSharedPtr<FTypeState>* Type = State->Types.Find(TypeId);
	if (!Type || !(*Type)->bActive)
	{
		return TModResult<FRegistration>::Failure(EError::NotRegistered);
	}
	if (Signature && (*Type)->Descriptor.Signature != Signature)
	{
		return TModResult<FRegistration>::Failure(EError::SignatureMismatch);
	}
	if (!OwnsScope(State, Scope.State) || (*Type)->Descriptor.Scope != Scope.State->Kind || !IsValid(Instance) ||
	    ((*Type)->Descriptor.Class && !Instance->IsA((*Type)->Descriptor.Class)))
	{
		return TModResult<FRegistration>::Failure(EError::ScopeMismatch);
	}
	if (!(*Type)->Descriptor.BlueprintClass.IsNull() &&
	    Instance->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return TModResult<FRegistration>::Failure(EError::ObjectUnavailable);
	}
	if (const EError Error =
	        CheckObject(Instance, Scope.State, (*Type)->Descriptor.bAllowWorldless, bAllowBeforeBeginPlay);
	    Error != EError::None)
	{
		return TModResult<FRegistration>::Failure(Error);
	}
	if (auto Calls = BindBlueprintCalls(**Type, *Instance->GetClass()); !Calls.IsSuccess())
	{
		return TModResult<FRegistration>::Failure(Calls.GetError());
	}
	State->Providers.RemoveAll(
	    [](const auto& Provider)
	    { return !Provider->bActive || !Provider->Type->bActive || !ScopeAlive(Provider->Scope); });
	for (const auto& Provider : State->Providers)
	{
		if (Provider->Service == Service && Provider->Type == *Type && Provider->Scope == Scope.State)
		{
			return TModResult<FRegistration>::Failure(EError::InvalidArgument);
		}
	}
	TSharedPtr<FProviderState> Provider = MakeShared<FProviderState>();
	Provider->Service = Service;
	Provider->bAllowBeforeBeginPlay = bAllowBeforeBeginPlay;
	Provider->bManagedService = World.IsValid();
	Provider->ExtensionWorld = MoveTemp(World);
	Provider->Scope = Scope.State;
	Provider->Type = *Type;
	Provider->Object = Instance;
	State->Providers.Add(Provider);
	FRegistration Registration;
	Registration.State = Provider;
	return TModResult<FRegistration>::Success(MoveTemp(Registration));
}

TModResult<FRegistration> FRegistry::RegisterLocalPlayerProvider(FName TypeId, const FScope& Scope)
{
	const auto* Type = State->Types.Find(TypeId);
	if (!Type || !(*Type)->bActive || !(*Type)->Descriptor.bLocalPlayerSubsystem)
	{
		return TModResult<FRegistration>::Failure(EError::NotRegistered);
	}
	if (!OwnsScope(State, Scope.State) || Scope.State->Kind != EScope::Player)
	{
		return TModResult<FRegistration>::Failure(EError::BindingExpired);
	}
	auto* Service = Scope.State->Player->GetSubsystemBase((*Type)->Descriptor.Class);
	return IsValid(Service) ? RegisterProvider(TypeId, Scope, Service)
	                        : TModResult<FRegistration>::Failure(EError::NotRegistered);
}

TModResult<FObjectBinding> FRegistry::BindProvider(FName TypeId, const TCHAR* Signature, const FCaller& Caller)
{
	return BindProvider(NAME_None, TypeId, Signature, Caller);
}

TModResult<FObjectBinding> FRegistry::BindService(FName Service, FName TypeId, const TCHAR* Signature,
                                                  const FCaller& Caller)
{
	if (Service.IsNone())
	{
		return TModResult<FObjectBinding>::Failure(EError::InvalidArgument);
	}
	return BindProvider(Service, TypeId, Signature, Caller);
}

TModResult<FObjectBinding> FRegistry::BindProvider(FName Service, FName TypeId, const TCHAR* Signature,
                                                   const FCaller& Caller)
{
	if (!IsInGameThread())
	{
		return TModResult<FObjectBinding>::Failure(EError::WrongThread);
	}
	if (!CallerAlive(State, Caller.State))
	{
		return TModResult<FObjectBinding>::Failure(EError::BindingExpired);
	}
	const TSharedPtr<FTypeState>* Type = State->Types.Find(TypeId);
	if (!Type || !(*Type)->bActive)
	{
		return TModResult<FObjectBinding>::Failure(EError::NotRegistered);
	}
	if ((*Type)->Descriptor.Signature != Signature)
	{
		return TModResult<FObjectBinding>::Failure(EError::SignatureMismatch);
	}
	const TSharedPtr<FScopeState> TargetScope =
	    (*Type)->Descriptor.Scope == EScope::World && Caller.State->Scope->Kind == EScope::Player
	        ? Caller.State->Scope->Parent
	        : Caller.State->Scope;
	for (const auto& Provider : State->Providers)
	{
		if (Provider->bActive && Provider->Service == Service && Provider->Type == *Type &&
		    Provider->Scope == TargetScope)
		{
			FObjectBinding Binding;
			Binding.State = MakeBinding(State, Caller.State, TargetScope, *Type, Provider->Object.Get());
			Binding.State->Provider = Provider;
			const EError Error = CheckBinding(Binding.State);
			if (Error != EError::None)
			{
				return TModResult<FObjectBinding>::Failure(Error);
			}
			auto Calls = BindBlueprintCalls(**Type, *Binding.State->Object->GetClass());
			return Calls.IsSuccess() ? TModResult<FObjectBinding>::Success(MoveTemp(Binding))
			                         : TModResult<FObjectBinding>::Failure(Calls.GetError());
		}
	}
	if (Service.IsNone() && TargetScope->Kind == EScope::World && (*Type)->Descriptor.Scope == EScope::World)
	{
		UWorld* World = TargetScope->World.Get();
		UClass* Class = (*Type)->Descriptor.Class;
		if (World && Class && Class->IsChildOf(UWorldSubsystem::StaticClass()))
		{
			// The collection resolves the exact class in this World.
			if (auto* Subsystem = World->GetSubsystemBase(Class))
			{
				FObjectBinding Binding;
				Binding.State = MakeBinding(State, Caller.State, TargetScope, *Type, Subsystem);
				const EError Error = CheckBinding(Binding.State);
				return Error == EError::None ? TModResult<FObjectBinding>::Success(MoveTemp(Binding))
				                             : TModResult<FObjectBinding>::Failure(Error);
			}
		}
	}
	return TModResult<FObjectBinding>::Failure(EError::NotRegistered);
}

TModResult<FObjectBinding> FRegistry::BindPayload(const FCaller& Caller, UObject& Object, FName TypeId,
                                                  const TCHAR* Signature)
{
	return BindWorldObject(Caller, Object, TypeId, Signature, true);
}

TModResult<FObjectBinding> FRegistry::BindWorldObject(const FCaller& Caller, UObject& Object, FName TypeId,
                                                      const TCHAR* Signature, bool bReadOnly, bool bWorldOwned)
{
	using FResult = TModResult<FObjectBinding>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	if (!CallerAlive(State, Caller.State))
	{
		return FResult::Failure(EError::BindingExpired);
	}
	const auto* Type = State->Types.Find(TypeId);
	if (!Type || (*Type)->Descriptor.Signature != Signature || (*Type)->Descriptor.Scope != EScope::World)
	{
		return FResult::Failure(EError::SignatureMismatch);
	}
	const auto& Blueprint = (*Type)->Descriptor.BlueprintClass;
	if (!Blueprint.IsNull())
	{
		const auto* Class = Blueprint.ResolveClass();
		if (!Class || !Object.IsA(Class))
		{
			return FResult::Failure(EError::ObjectUnavailable);
		}
	}
	FObjectBinding Binding;
	Binding.State = MakeBinding(State, Caller.State, Caller.State->Scope, *Type, &Object);
	Binding.State->bReadOnly = bReadOnly;
	Binding.State->bWorldOwned = bWorldOwned;
	if (const EError Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return FResult::Failure(Error);
	}
	return FResult::Success(MoveTemp(Binding));
}

UClass* FRegistry::FindWorldType(FName TypeId, FString& OutSignature) const
{
	OutSignature.Reset();
	if (!IsInGameThread() || !State || !State->bActive)
	{
		return nullptr;
	}
	const auto* Type = State->Types.Find(TypeId);
	if (!Type || !(*Type)->bActive || (*Type)->Descriptor.Scope != EScope::World)
	{
		return nullptr;
	}
	OutSignature = (*Type)->Descriptor.Signature;
	const auto& Descriptor = (*Type)->Descriptor;
	return Descriptor.Class ? Descriptor.Class : Descriptor.BlueprintClass.ResolveClass();
}

FSoftClassPath FRegistry::FindBlueprintWorldType(FName TypeId, FString& OutSignature) const
{
	OutSignature.Reset();
	const auto* Type = IsInGameThread() && State && State->bActive ? State->Types.Find(TypeId) : nullptr;
	if (!Type || !(*Type)->bActive || (*Type)->Descriptor.Scope != EScope::World ||
	    (*Type)->Descriptor.BlueprintClass.IsNull())
	{
		return {};
	}
	OutSignature = (*Type)->Descriptor.Signature;
	return (*Type)->Descriptor.BlueprintClass;
}

TModResult<FObjectBinding> FObjectBinding::Borrow(TWeakPtr<const uint8> Lifetime) const
{
	using FResult = TModResult<FObjectBinding>;
	if (const EError Error = CheckBinding(State); Error != EError::None)
	{
		return FResult::Failure(Error);
	}
	FObjectBinding Copy;
	Copy.State = MakeShared<FBindingState>(*State);
	Copy.State->bBorrowed = true;
	Copy.State->BorrowLifetime = MoveTemp(Lifetime);
	return FResult::Success(MoveTemp(Copy));
}

const FString* FRegistry::FindLocalPlayerSignature(FName TypeId) const
{
	const auto* Type = IsInGameThread() && State && State->bActive ? State->Types.Find(TypeId) : nullptr;
	return Type && (*Type)->bActive && (*Type)->Descriptor.bLocalPlayerSubsystem &&
	               (*Type)->Descriptor.Scope == EScope::Player
	           ? &(*Type)->Descriptor.Signature
	           : nullptr;
}

TModResult<const void*> FObjectBinding::ResolveCalls(FName TypeId, const TCHAR* Signature) const
{
	if (const EError Error = CheckBinding(State); Error != EError::None)
	{
		return TModResult<const void*>::Failure(Error);
	}
	if (State->Type->Descriptor.TypeId != TypeId || State->Type->Descriptor.Signature != Signature)
	{
		return TModResult<const void*>::Failure(EError::SignatureMismatch);
	}
	return TModResult<const void*>::Success(State->Type->Descriptor.Calls);
}

FServiceInvocation::~FServiceInvocation()
{
	if (World)
	{
		Target.Reset();
		World->FinishDispatch();
	}
}

TModResult<UObject*> FHostAccess::Enter(const FObjectBinding& Binding, FName TypeId, EScope Scope,
                                        TConstArrayView<FName> Permissions, bool bMutable,
                                        FServiceInvocation* Invocation)
{
	if (const EError Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return TModResult<UObject*>::Failure(Error);
	}
	const auto& Target = Binding.State;
	if (Target->Type->Descriptor.TypeId != TypeId || Target->Scope->Kind != Scope)
	{
		return TModResult<UObject*>::Failure(EError::ScopeMismatch);
	}
	if (bMutable && Target->bReadOnly)
	{
		return TModResult<UObject*>::Failure(EError::ReadOnly);
	}
	if (const auto& Grants = Target->Caller->Permissions; Grants.IsSet())
	{
		for (FName Permission : Permissions)
		{
			if (!Grants->Contains(Permission))
			{
				return TModResult<UObject*>::Failure(EError::PermissionDenied);
			}
		}
	}
	if (Target->Provider && Target->Provider->bManagedService)
	{
		auto World = Target->Provider->ExtensionWorld.Pin();
		if (!World)
		{
			return TModResult<UObject*>::Failure(EError::NotReady);
		}
		const FCaller* Cleaning = World->CleanupOwner ? World->Callers.Find(World->CleanupOwner.GetValue()) : nullptr;
		if (World->Phase != FModExtensionWorld::EState::Ready &&
		    !(World->Phase == FModExtensionWorld::EState::Preparing && World->bBindingServices) &&
		    !(Cleaning && Cleaning->State == Target->Caller))
		{
			return TModResult<UObject*>::Failure(EError::NotReady);
		}
		if (!Invocation || Invocation->World)
		{
			return TModResult<UObject*>::Failure(EError::InvalidArgument);
		}
		// LIFETIME: Hold the target and a dispatch slot through the service
		// call. The guard releases them after the bridge returns.
		++World->Depth;
		Invocation->Target.Reset(Target->Object.Get());
		Invocation->World = MoveTemp(World);
	}
	return TModResult<UObject*>::Success(Target->Object.Get());
}

TModResult<TSharedPtr<const FBlueprintCall>> FHostAccess::ResolveBlueprintCall(const FObjectBinding& Binding,
                                                                               UObject& Target, int32 Index)
{
	using FResult = TModResult<TSharedPtr<const FBlueprintCall>>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	if (!Binding.State || Binding.State->Object.Get() != &Target || !Binding.State->Scope->World.IsValid() ||
	    Binding.State->Scope->World->bIsTearingDown)
	{
		return FResult::Failure(EError::BindingExpired);
	}
	auto Calls = BindBlueprintCalls(*Binding.State->Type, *Target.GetClass());
	if (!Calls.IsSuccess())
	{
		return FResult::Failure(Calls.GetError());
	}
	const auto* Bound = Calls.GetValue();
	return Bound && Bound->IsValidIndex(Index) ? FResult::Success((*Bound)[Index])
	                                           : FResult::Failure(EError::SignatureMismatch);
}

TModResult<void> FHostAccess::ValidateObjectInput(const FObjectBinding& Binding, const UObject* Object)
{
	if (const EError Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return TModResult<void>::Failure(Error);
	}
	if (!Object)
	{
		return TModResult<void>::Success();
	}
	if (!IsValid(Object))
	{
		return TModResult<void>::Failure(EError::ObjectUnavailable);
	}
	if (const UWorld* World = Object->GetWorld(); World && World != Binding.State->Scope->World.Get())
	{
		return TModResult<void>::Failure(EError::ScopeMismatch);
	}
	return TModResult<void>::Success();
}

TModResult<UObject*> FHostAccess::ResolveObjectInput(const FObjectBinding& Binding, UClass* Class, const ANSICHAR* Path,
                                                     uint32 Size)
{
	if (const EError Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return TModResult<UObject*>::Failure(Error);
	}
	if (!Path && Size == 0)
	{
		return TModResult<UObject*>::Success(nullptr);
	}
	constexpr uint32 MaxObjectPathBytes = 4096;
	if (!Class || !Path || Size == 0 || Size > MaxObjectPathBytes || std::memchr(Path, 0, Size))
	{
		return TModResult<UObject*>::Failure(EError::InvalidArgument);
	}
	const FUTF8ToTCHAR Decoded(Path, static_cast<int32>(Size));
	const FString FullPath(Decoded.Length(), Decoded.Get());
	UObject* Object = StaticFindObjectSafe(Class, nullptr, *FullPath);
	if (!IsValid(Object) || !Object->GetPathName().Equals(FullPath, ESearchCase::CaseSensitive))
	{
		return TModResult<UObject*>::Failure(EError::ObjectUnavailable);
	}
	const auto Result = ValidateObjectInput(Binding, Object);
	return Result.IsSuccess() ? TModResult<UObject*>::Success(Object)
	                          : TModResult<UObject*>::Failure(Result.GetError());
}

TModResult<FObjectBinding> FHostAccess::ProjectObject(const FObjectBinding& Source, UObject* Object, FName TypeId,
                                                      const TCHAR* Signature, bool bReadOnly)
{
	if (const EError Error = CheckBinding(Source.State); Error != EError::None)
	{
		return TModResult<FObjectBinding>::Failure(Error);
	}
	if (!IsValid(Object))
	{
		return TModResult<FObjectBinding>::Failure(EError::ObjectUnavailable);
	}
	const auto& Registry = Source.State->Registry;
	const TSharedPtr<FTypeState>* Type = Registry->Types.Find(TypeId);
	if (!Type || !(*Type)->bActive)
	{
		return TModResult<FObjectBinding>::Failure(EError::NotRegistered);
	}
	if ((*Type)->Descriptor.Signature != Signature)
	{
		return TModResult<FObjectBinding>::Failure(EError::SignatureMismatch);
	}
	if ((*Type)->Descriptor.Scope != EScope::World || !(*Type)->Descriptor.Class ||
	    !Object->IsA((*Type)->Descriptor.Class))
	{
		return TModResult<FObjectBinding>::Failure(EError::ScopeMismatch);
	}
	const TSharedPtr<FScopeState> WorldScope =
	    Source.State->Scope->Kind == EScope::Player ? Source.State->Scope->Parent : Source.State->Scope;
	if (const EError Error = CheckObject(Object, WorldScope, (*Type)->Descriptor.bAllowWorldless);
	    Error != EError::None)
	{
		return TModResult<FObjectBinding>::Failure(Error);
	}
	FObjectBinding Result;
	Result.State = MakeBinding(Registry, Source.State->Caller, WorldScope, *Type, Object);
	Result.State->Provider = Source.State->Provider;
	Result.State->bBorrowed = Source.State->bBorrowed;
	Result.State->BorrowLifetime = Source.State->BorrowLifetime;
	Result.State->bReadOnly =
	    bReadOnly || (Source.State->bReadOnly && ((*Type)->Descriptor.bFullView || Source.State->bBorrowed));
	return TModResult<FObjectBinding>::Success(MoveTemp(Result));
}

void FNativeAccess::StoreHostQuery(const TCHAR* Module, const TCHAR* Symbol, void* Query)
{
	check(IsInGameThread());
	GetNativeQueries().Add(TPair<FString, FString>(Module, Symbol), Query);
}

void* FNativeAccess::FindHostQuery(const TCHAR* Module, const TCHAR* Symbol)
{
	return IsInGameThread() ? GetNativeQueries().FindRef(TPair<FString, FString>(Module, Symbol)) : nullptr;
}

void FNativeAccess::ForgetHostQueries(const TCHAR* Module)
{
	check(IsInGameThread());
	for (auto Iter = GetNativeQueries().CreateIterator(); Iter; ++Iter)
	{
		if (Iter.Key().Key == Module)
		{
			Iter.RemoveCurrent();
		}
	}
}

TModResult<FObjectBinding> FNativeAccess::ResolveAnyObject(uint64 Context, uint64 Object)
{
	using FResult = TModResult<FObjectBinding>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	const auto* Entry = FindNativeContext(Context);
	const auto* Binding = Entry ? Entry->Objects.Find(Object) : nullptr;
	if (const EError Error = CheckBinding(Binding ? Binding->State : nullptr); Error != EError::None)
	{
		return FResult::Failure(Error);
	}
	return FResult::Success(*Binding);
}

bool FNativeAccess::OwnsContext(uint64 Context, const FCaller& Caller)
{
	const auto* Entry = IsInGameThread() ? FindNativeContext(Context) : nullptr;
	return Entry && Entry->Caller == Caller.State;
}

bool FNativeAccess::ReadSDKObjectPath(uint64 Context, uint64 Object, bool bWritable, FString& OutPath)
{
	OutPath.Reset();
	const auto Result = ResolveAnyObject(Context, Object);
	if (!Result.IsSuccess() || (bWritable && Result.GetValue().State->bReadOnly))
	{
		return false;
	}
	OutPath = Result.GetValue().State->Object->GetPathName();
	return true;
}

bool FNativeAccess::MatchesObject(uint64 Context, uint64 Object, const UObject& Source)
{
	const auto Binding = ResolveAnyObject(Context, Object);
	return Binding.IsSuccess() && Binding.GetValue().State->Object.Get() == &Source;
}

TModResult<const UObject*> FNativeAccess::ReadPayloadObject(const FObjectBinding& Binding)
{
	using FResult = TModResult<const UObject*>;
	if (const auto Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return FResult::Failure(Error);
	}
	return Binding.State->bBorrowed ? FResult::Success(Binding.State->Object.Get())
	                                : FResult::Failure(EError::ReadOnly);
}

TModResult<FNativeContext> FNativeAccess::Open(FRegistry& Registry, const FCaller& Caller, bool bExposeScope)
{
	if (!IsInGameThread())
	{
		return TModResult<FNativeContext>::Failure(EError::WrongThread);
	}
	PruneNativeContexts();
	if (!CallerAlive(Registry.State, Caller.State))
	{
		return TModResult<FNativeContext>::Failure(EError::BindingExpired);
	}
	const uint64 Context = AllocateNativeToken();
	const uint64 Scope = AllocateNativeToken();
	if (!Context || !Scope)
	{
		return TModResult<FNativeContext>::Failure(EError::InvalidArgument);
	}
	FNativeState Entry;
	Entry.Registry = Registry.State;
	Entry.Caller = Caller.State;
	Entry.Scope = bExposeScope ? Scope : 0;
	NativeContexts.Add(Context, MoveTemp(Entry));
	return TModResult<FNativeContext>::Success({Context, bExposeScope ? Scope : 0});
}

TModResult<void> FNativeAccess::Close(uint64 Context)
{
	if (!IsInGameThread())
	{
		return TModResult<void>::Failure(EError::WrongThread);
	}
	return NativeContexts.Remove(Context) ? TModResult<void>::Success()
	                                      : TModResult<void>::Failure(EError::BindingExpired);
}

TModResult<FObjectBinding> FNativeAccess::Resolve(uint64 Context, uint64 Target, FName TypeId, const TCHAR* Signature)
{
	if (!IsInGameThread())
	{
		return TModResult<FObjectBinding>::Failure(EError::WrongThread);
	}
	FNativeState* Entry = FindNativeContext(Context);
	if (!Entry || !Target)
	{
		return TModResult<FObjectBinding>::Failure(EError::BindingExpired);
	}
	FObjectBinding* Binding = nullptr;
	if (Target == Entry->Scope)
	{
		Binding = Entry->Providers.Find(TypeId);
		if (!Binding)
		{
			const auto* Type = Entry->Registry->Types.Find(TypeId);
			if (!Type || !(*Type)->bActive)
			{
				return TModResult<FObjectBinding>::Failure(EError::NotRegistered);
			}
			const auto Scope =
			    (*Type)->Descriptor.Scope == EScope::World && Entry->Caller->Scope->Kind == EScope::Player
			        ? Entry->Caller->Scope->Parent
			        : Entry->Caller->Scope;
			for (const auto& Provider : Entry->Registry->Providers)
			{
				if (Provider->bActive && Provider->Service.IsNone() && Provider->Type == *Type &&
				    Provider->Scope == Scope)
				{
					FObjectBinding Value;
					Value.State = MakeBinding(Entry->Registry, Entry->Caller, Scope, *Type, Provider->Object.Get());
					Value.State->Provider = Provider;
					Binding = &Entry->Providers.Add(TypeId, MoveTemp(Value));
					break;
				}
			}
		}
	}
	else
	{
		// SECURITY: An object token is meaningful only in the context
		// that published it. Scope tokens use the provider lookup above.
		Binding = Entry->Objects.Find(Target);
	}
	if (!Binding)
	{
		return TModResult<FObjectBinding>::Failure(EError::NotRegistered);
	}
	using FResult = TModResult<FObjectBinding>;
	const auto Calls = Binding->ResolveCalls(TypeId, Signature);
	if (Calls.IsSuccess())
	{
		return FResult::Success(*Binding);
	}
	if (Calls.GetError() != EError::SignatureMismatch || Target == Entry->Scope ||
	    Binding->State->Type->Descriptor.TypeId == TypeId)
	{
		return FResult::Failure(Calls.GetError());
	}
	const auto& Derived = Binding->State->Type->Descriptor.BlueprintClass;
	const auto* BaseType = Entry->Registry->Types.Find(TypeId);
	if (Derived.IsNull() || !BaseType || !(*BaseType)->bActive || (*BaseType)->Descriptor.Scope != EScope::World ||
	    (*BaseType)->Descriptor.Signature != Signature)
	{
		return FResult::Failure(EError::SignatureMismatch);
	}
	const auto* DerivedClass = Derived.ResolveClass();
	const auto& Base = (*BaseType)->Descriptor;
	const auto* BaseClass = Base.Class ? Base.Class : Base.BlueprintClass.ResolveClass();
	if (!DerivedClass || !BaseClass || DerivedClass == BaseClass || !DerivedClass->IsChildOf(BaseClass))
	{
		return FResult::Failure(EError::SignatureMismatch);
	}
	FObjectBinding BaseBinding;
	BaseBinding.State = MakeShared<FBindingState>(*Binding->State);
	BaseBinding.State->Type = *BaseType;
	const auto BaseCalls = BaseBinding.ResolveCalls(TypeId, Signature);
	return BaseCalls.IsSuccess() ? FResult::Success(MoveTemp(BaseBinding)) : FResult::Failure(BaseCalls.GetError());
}

TModResult<FObjectBinding> FNativeAccess::ResolveObject(uint64 Context, uint64 Target, FName TypeId,
                                                        const TCHAR* Signature)
{
	using FResult = TModResult<FObjectBinding>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	FNativeState* Entry = FindNativeContext(Context);
	if (!Entry)
	{
		return FResult::Failure(EError::BindingExpired);
	}
	const FObjectBinding* Binding = Entry->Objects.Find(Target);
	if (!Binding)
	{
		return FResult::Failure(EError::NotRegistered);
	}
	auto Calls = Binding->ResolveCalls(TypeId, Signature);
	return Calls.IsSuccess() ? FResult::Success(*Binding) : FResult::Failure(Calls.GetError());
}

TModResult<uint64> FNativeAccess::Publish(uint64 Context, FObjectBinding Binding)
{
	if (!IsInGameThread())
	{
		return TModResult<uint64>::Failure(EError::WrongThread);
	}
	FNativeState* Entry = FindNativeContext(Context);
	if (!Entry || !Binding.State || Binding.State->Caller != Entry->Caller ||
	    Binding.State->Registry != Entry->Registry)
	{
		return TModResult<uint64>::Failure(EError::ScopeMismatch);
	}
	if (const EError Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return TModResult<uint64>::Failure(Error);
	}
	for (auto It = Entry->Objects.CreateIterator(); It; ++It)
	{
		const auto& Existing = It.Value().State;
		if (CheckBinding(Existing) != EError::None)
		{
			It.RemoveCurrent();
		}
		else if (Existing->Object == Binding.State->Object && Existing->Type == Binding.State->Type &&
		         Existing->bBorrowed == Binding.State->bBorrowed &&
		         Existing->bWorldOwned == Binding.State->bWorldOwned &&
		         (!Existing->bBorrowed || Existing->BorrowLifetime.Pin() == Binding.State->BorrowLifetime.Pin()) &&
		         Existing->Scope == Binding.State->Scope && Existing->Provider == Binding.State->Provider &&
		         Existing->bReadOnly == Binding.State->bReadOnly)
		{
			return TModResult<uint64>::Success(It.Key());
		}
	}
	const uint64 Token = AllocateNativeToken();
	if (!Token)
	{
		return TModResult<uint64>::Failure(EError::InvalidArgument);
	}
	Entry->Objects.Add(Token, MoveTemp(Binding));
	return TModResult<uint64>::Success(Token);
}

TModResult<void> FNativeAccess::Release(uint64 Context, uint64 Object)
{
	if (!IsInGameThread())
	{
		return TModResult<void>::Failure(EError::WrongThread);
	}
	FNativeState* Entry = FindNativeContext(Context);
	return Entry && Entry->Objects.Remove(Object) ? TModResult<void>::Success()
	                                              : TModResult<void>::Failure(EError::BindingExpired);
}
} // namespace Mod::API
