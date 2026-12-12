// Copyright (c) 2026 Nelaric Contributors
// Registers exported views and authorizes scoped object bindings.
#include "ModAPIRegistry.h"

#include "ModAPIRegistryState.h"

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
namespace Private
{
namespace
{
bool ScopeAlive(const TSharedPtr<FScopeState>& Scope)
{
	return Scope && Scope->bActive && Scope->World.IsValid() &&
	       (Scope->Kind == EScope::World || (Scope->Player.IsValid() && ScopeAlive(Scope->Parent)));
}

bool OwnsScope(const TSharedPtr<FRegistryState>& Registry, const TSharedPtr<FScopeState>& Scope)
{
	return Registry && Registry->bActive && ScopeAlive(Scope) && Scope->Registry.Pin() == Registry;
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

} // namespace

bool CallerAlive(const TSharedPtr<FRegistryState>& Registry, const TSharedPtr<FCallerState>& Caller)
{
	return Caller && Caller->bActive && Caller->Registry.Pin() == Registry && OwnsScope(Registry, Caller->Scope);
}

const TSharedPtr<FTypeState>* FindActiveType(const FRegistryState& Registry, FName TypeId)
{
	const auto* Type = Registry.Types.Find(TypeId);
	return Type && (*Type)->bActive ? Type : nullptr;
}

const TSharedPtr<FScopeState>& SelectProviderScope(EScope ProviderScope, const TSharedPtr<FScopeState>& CallerScope)
{
	return ProviderScope == EScope::World && CallerScope->Kind == EScope::Player ? CallerScope->Parent : CallerScope;
}

TSharedPtr<FProviderState> FindActiveProvider(const FRegistryState& Registry, const FName Service,
                                              const TSharedPtr<FTypeState>& Type, const TSharedPtr<FScopeState>& Scope)
{
	for (const auto& Provider : Registry.Providers)
	{
		if (Provider->bActive && Provider->Service == Service && Provider->Type == Type && Provider->Scope == Scope)
		{
			return Provider;
		}
	}
	return nullptr;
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

namespace
{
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

} // namespace

TSharedPtr<FBindingState> MakeBinding(const TSharedPtr<FRegistryState>& Registry,
                                      const TSharedPtr<FCallerState>& Caller, const TSharedPtr<FScopeState>& Scope,
                                      const TSharedPtr<FTypeState>& Type, UObject* Object,
                                      TSharedPtr<FProviderState> Provider)
{
	TSharedPtr<FBindingState> Result = MakeShared<FBindingState>();
	Result->Registry = Registry;
	Result->Caller = Caller;
	Result->Scope = Scope;
	Result->Type = Type;
	Result->Object = Object;
	Result->Provider = MoveTemp(Provider);
	return Result;
}
} // namespace Private

using Private::BindBlueprintCalls;
using Private::CallerAlive;
using Private::CheckBinding;
using Private::CheckObject;
using Private::FindActiveProvider;
using Private::FindActiveType;
using Private::MakeBinding;
using Private::OwnsScope;
using Private::PruneNativeContexts;
using Private::ScopeAlive;
using Private::SelectProviderScope;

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
	const auto* Type = FindActiveType(*State, TypeId);
	if (!Type)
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
	using FResult = TModResult<FObjectBinding>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	if (!CallerAlive(State, Caller.State))
	{
		return FResult::Failure(EError::BindingExpired);
	}
	const auto* Type = FindActiveType(*State, TypeId);
	if (!Type)
	{
		return FResult::Failure(EError::NotRegistered);
	}
	const auto& Descriptor = (*Type)->Descriptor;
	if (Descriptor.Signature != Signature)
	{
		return FResult::Failure(EError::SignatureMismatch);
	}

	const auto Scope = SelectProviderScope(Descriptor.Scope, Caller.State->Scope);
	const auto Provider = FindActiveProvider(*State, Service, *Type, Scope);
	UObject* Target = nullptr;
	if (Provider)
	{
		Target = Provider->Object.Get();
	}
	else
	{
		// An unregistered default World view may be provided by the engine
		// subsystem collection. It matches the exact class in this World.
		if (!Service.IsNone() || Scope->Kind != EScope::World || Descriptor.Scope != EScope::World)
		{
			return FResult::Failure(EError::NotRegistered);
		}
		UWorld* World = Scope->World.Get();
		UClass* Class = Descriptor.Class;
		if (!World || !Class || !Class->IsChildOf(UWorldSubsystem::StaticClass()))
		{
			return FResult::Failure(EError::NotRegistered);
		}
		Target = World->GetSubsystemBase(Class);
		if (!Target)
		{
			return FResult::Failure(EError::NotRegistered);
		}
	}

	FObjectBinding Binding;
	Binding.State = MakeBinding(State, Caller.State, Scope, *Type, Target, Provider);
	if (const EError Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return FResult::Failure(Error);
	}
	if (Provider)
	{
		const auto Calls = BindBlueprintCalls(**Type, *Binding.State->Object->GetClass());
		if (!Calls.IsSuccess())
		{
			return FResult::Failure(Calls.GetError());
		}
	}
	return FResult::Success(MoveTemp(Binding));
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
		if (World->Phase != FModExtensionWorld::EPhase::Ready &&
		    !(World->Phase == FModExtensionWorld::EPhase::Preparing && World->bBindingServices) &&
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
		++World->DispatchDepth;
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
	const TSharedPtr<FScopeState> WorldScope = SelectProviderScope(EScope::World, Source.State->Scope);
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

} // namespace Mod::API
