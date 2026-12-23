// Copyright (c) 2026 Nelaric Contributors
#include "ModObject.h"

#include "Components/ActorComponent.h"
#include "ConvenienceWorld.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ModAPIHostSubsystem.h"

namespace Mod::Convenience
{
namespace
{
bool InWorld(const FExposure& Entry, UWorld* World)
{
	if (!World || !Entry.Owner.IsValid() || Entry.Owner->GetWorld() != World || !Entry.Object.IsValid())
	{
		return false;
	}
	UWorld* ObjectWorld = Entry.Object->GetWorld();
	return !ObjectWorld || ObjectWorld == World;
}
} // namespace

bool PublishObject(UObject* Owner, FName Alias, UObject* Instance, FName Type)
{
	const auto State = StateFor(Owner);
	if (!State || !IsHost(Owner) || !IsHost(Instance) || Instance->IsTemplate() ||
	    (Instance->GetWorld() && Instance->GetWorld() != Owner->GetWorld()))
	{
		return false;
	}
	if (Alias.IsNone())
	{
		Alias = Instance->GetFName();
	}
	if (const auto* Previous = State->Objects.Find(Alias); Previous && InWorld(*Previous, State->World.Get()))
	{
		if (Previous->Owner.Get() != Owner)
		{
			return false;
		}
		if (Previous->Object.Get() == Instance)
		{
			return true;
		}
	}
	State->Objects.Remove(Alias);
	FExposure Entry{Owner, Instance, {}};
	if (!Type.IsNone())
	{
		auto* Game = State->World->GetGameInstance();
		auto* Host = Game ? Game->GetSubsystem<UModAPIHostSubsystem>() : nullptr;
		if (!Host)
		{
			return false;
		}
		auto Registration = Host->RegisterWorldProvider(Type, Instance);
		if (!Registration.IsSuccess())
		{
			return false;
		}
		Entry.Registration = MakeShared<API::FRegistration>(MoveTemp(Registration.GetValue()));
	}
	State->Objects.Add(Alias, MoveTemp(Entry));
	return true;
}

UObject* Lookup(const UObject* Context, FName Alias, UClass* Class)
{
	const auto State = StateFor(Context);
	if (!State || !IsHost(Context))
	{
		return nullptr;
	}
	UObject* Found = nullptr;
	for (const auto& Pair : State->Objects)
	{
		if ((!Alias.IsNone() && Pair.Key != Alias) || !InWorld(Pair.Value, State->World.Get()))
		{
			continue;
		}
		UObject* Candidate = Pair.Value.Object.Get();
		if (Candidate->IsA(Class))
		{
			if (Found && Found != Candidate)
			{
				return nullptr;
			}
			Found = Candidate;
		}
	}
	return Found;
}

bool PublishFactory(UObject* Context, UClass* Type, FName Alias)
{
	const auto State = StateFor(Context);
	if (!State || !IsHost(Context) || !IsValid(Type) ||
	    Type->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
	    Type->IsChildOf(AActor::StaticClass()) || Type->IsChildOf(UActorComponent::StaticClass()))
	{
		return false;
	}
	const FName Key = Alias.IsNone() ? FName(Type->GetPathName()) : Alias;
	if (const auto* Existing = State->Factories.Find(Key);
	    Existing && Existing->Owner.IsValid() && Existing->Owner.Get() != Context)
	{
		return false;
	}
	State->Factories.Add(Key, FExposure{Context, Type, {}});
	return true;
}

UObject* Construct(UObject* Context, UClass* Requested, FName Alias)
{
	const auto State = StateFor(Context);
	if (!State || !IsHost(Context))
	{
		return nullptr;
	}
	const FName Key = Alias.IsNone() ? FName(Requested->GetPathName()) : Alias;
	const auto* Factory = State->Factories.Find(Key);
	auto* Type = Factory ? Cast<UClass>(Factory->Object.Get()) : nullptr;
	if (!Type || !Factory->Owner.IsValid() || Factory->Owner->GetWorld() != State->World.Get() ||
	    !Type->IsChildOf(Requested) || !Context->IsA(Type->ClassWithin))
	{
		return nullptr;
	}
	return ::NewObject<UObject>(Context, Type, NAME_None, RF_Transient);
}

bool CanRetain(const UObject* Object)
{
	return IsInGameThread() && IsHost(Object);
}
} // namespace Mod::Convenience

namespace Mod
{
bool HideObject(UObject* Owner, UObject* Object)
{
	const auto State = Convenience::StateFor(Owner);
	bool bRemoved = false;
	if (State && Object)
	{
		for (auto* Table : {&State->Objects, &State->Factories})
		{
			for (auto It = Table->CreateIterator(); It; ++It)
			{
				if (It.Value().Owner.Get() == Owner && It.Value().Object.Get() == Object)
				{
					It.RemoveCurrent();
					bRemoved = true;
				}
			}
		}
	}
	return bRemoved;
}

bool ExposePlayer(ULocalPlayer* Player, FName Alias)
{
	return Convenience::PublishObject(Player, Alias, Player, NAME_None);
}
} // namespace Mod
