// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstance.cpp
 * @brief Resolves active package identities and scopes host API access to
 * live Mod instances.
 */
#include "ModInstance.h"

#include "ModLifecycleSubsystem.h"
#include "ModPackageIdentity.h"

#include "Engine/LatentActionManager.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "UObject/ObjectKey.h"

namespace
{
struct FExtensionIdentity
{
	TWeakObjectPtr<UWorld> World;
	FString ModId;
};

// LIFETIME: This Game Thread map stores weak Worlds. ReleaseExtensions
// removes the identity with its timers, latent actions and API bindings.
TMap<FObjectKey, FExtensionIdentity> ExtensionIdentities;
struct FGameInstanceIdentity
{
	FString ModId;
	TOptional<TWeakObjectPtr<UWorld>> ScopedWorld;
};
TMap<FObjectKey, FGameInstanceIdentity> GameInstanceIdentities;

UModInstance::FAcquireModService ServiceResolver = nullptr;
UModInstance::FAcquireWorldAPI WorldAPIResolver = nullptr;
UModInstance::FResolveHostAPI HostAPIResolver = nullptr;
UModInstance::FRevokeWorldAPIs WorldAPIRevoker = nullptr;
} // namespace

Mod::FScopedModWorld::FScopedModWorld(const UObject* Instance, UWorld* World)
{
	if (Instance && IsInGameThread())
	{
		if (auto* Identity = GameInstanceIdentities.Find(FObjectKey(Instance)))
		{
			Owner = Instance;
			Previous = Identity->ScopedWorld;
			Identity->ScopedWorld.Emplace(World);
		}
	}
}

Mod::FScopedModWorld::~FScopedModWorld()
{
	if (Owner)
	{
		if (auto* Identity = GameInstanceIdentities.Find(FObjectKey(Owner)))
		{
			Identity->ScopedWorld = Previous;
		}
	}
}

UWorld* UModInstance::GetWorld() const
{
	if (IsInGameThread())
	{
		if (const auto* Entry = ExtensionIdentities.Find(FObjectKey(this)))
		{
			return Entry->World.Get();
		}
		if (const auto* Entry = GameInstanceIdentities.Find(FObjectKey(this)); Entry && Entry->ScopedWorld)
		{
			return Entry->ScopedWorld->Get();
		}
	}
	const auto* GameInstance = GetTypedOuter<UGameInstance>();
	return GameInstance ? GameInstance->GetWorld() : nullptr;
}

void UModInstance::SetExtensionWorld(UModInstance& Instance, UWorld& World, FString ModId)
{
	check(IsInGameThread());
	ExtensionIdentities.Add(FObjectKey(&Instance), {&World, MoveTemp(ModId)});
}

void UModInstance::SetExtensionGameInstance(FString ModId)
{
	check(IsInGameThread());
	GameInstanceIdentities.Add(FObjectKey(this), {MoveTemp(ModId), {}});
}

void UModInstance::ReleaseExtensionGameInstance()
{
	check(IsInGameThread());
	const FObjectKey Key(this);
	if (GameInstanceIdentities.Contains(Key))
	{
		const Mod::FScopedModWorld Scope(this, nullptr);
		ExecuteOnModBeforeUnload();
		RevokeWorldAPIs();
		GameInstanceIdentities.Remove(Key);
	}
}

void UModInstance::ClearExtensionWorldActions(UWorld& World)
{
	check(IsInGameThread());
	World.GetLatentActionManager().RemoveActionsForObject(this);
	World.GetTimerManager().ClearAllTimersForObject(this);
}

void UModInstance::RegisterExtensions()
{
	check(IsInGameThread());
	ExecuteOnModRegister();
}

void UModInstance::BindExtensions()
{
	check(IsInGameThread());
	ExecuteOnModBind();
}

void UModInstance::ReleaseExtensions(bool bNotify)
{
	check(IsInGameThread());
	if (!ExtensionIdentities.Contains(FObjectKey(this)))
	{
		return;
	}
	if (bNotify)
	{
		ExecuteOnModBeforeUnload();
	}
	if (UWorld* World = GetWorld())
	{
		ClearExtensionWorldActions(*World);
	}
	RevokeWorldAPIs();
	ExtensionIdentities.Remove(FObjectKey(this));
}

FString UModInstance::GetModId() const
{
	check(IsInGameThread());
	if (const auto* Entry = ExtensionIdentities.Find(FObjectKey(this)))
	{
		return Entry->ModId;
	}
	if (const auto* Entry = GameInstanceIdentities.Find(FObjectKey(this)))
	{
		return Entry->ModId;
	}
	const auto* Game = GetTypedOuter<UGameInstance>();
	const auto* Lifecycle = Game ? Game->GetSubsystem<UModLifecycleSubsystem>() : nullptr;
	const FString* Id = Lifecycle ? Lifecycle->FindModId(*this) : nullptr;
	return Id ? *Id : FString();
}

FGuid UModInstance::GetModGuid() const
{
	const FString ModId = GetModId();
	return ModId.IsEmpty() ? FGuid() : Mod::Loader::Private::FindMountedGuid(ModId);
}

bool UModInstance::AcquireModService(FName ServiceId, FName TypeId, const TCHAR* Signature, uint64& OutContext,
                                     uint64& OutObject)
{
	OutContext = 0;
	OutObject = 0;
	return IsInGameThread() && ServiceResolver &&
	       ServiceResolver(*this, ServiceId, TypeId, Signature, OutContext, OutObject);
}

void UModInstance::SetServiceBridge(FAcquireModService Acquire)
{
	check(IsInGameThread());
	ServiceResolver = Acquire;
}

bool UModInstance::AcquireWorldAPI(FName TypeId, const TCHAR* Signature, uint64& OutContext, uint64& OutObject)
{
	OutContext = 0;
	OutObject = 0;
	return IsInGameThread() && WorldAPIResolver && WorldAPIResolver(*this, TypeId, Signature, OutContext, OutObject);
}

void UModInstance::SetHostAPIBridge(FAcquireWorldAPI Acquire, FResolveHostAPI Resolve, FRevokeWorldAPIs Revoke)
{
	check(IsInGameThread());
	WorldAPIResolver = Acquire;
	HostAPIResolver = Resolve;
	WorldAPIRevoker = Revoke;
}

void UModInstance::RevokeWorldAPIs()
{
	if (WorldAPIRevoker)
	{
		WorldAPIRevoker(*this);
	}
}

void* UModInstance::ResolveHostAPI(const char* Module, const char* Symbol)
{
	return IsInGameThread() && HostAPIResolver ? HostAPIResolver(Module, Symbol) : nullptr;
}
