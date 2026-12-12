// Copyright (c) 2026 Nelaric Contributors
// Resolves authorized native object aliases and manages World-owned handles.
#include "ModNativeExtension.h"

#include "Components/ActorComponent.h"
#include "Containers/StringConv.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "ModAPIHostSubsystem.h"
#include "ModExtensionWorld.h"

namespace Mod::Extension
{
using API::FNativeAccess;

namespace
{
bool ReadIdentifier(UMF_NativeString Value, FString& Out)
{
	if (!Value.Data || !Value.Size || Value.Size > 128)
	{
		return false;
	}
	for (const char Ch : TArrayView<const char>(Value.Data, static_cast<int32>(Value.Size)))
	{
		if (Ch < 33 || Ch > 126)
		{
			return false;
		}
		Out.AppendChar(static_cast<TCHAR>(Ch));
	}
	return true;
}
} // namespace

void FNativeExtension::ReleaseObjectAccess()
{
	if (PersistentContext.Context)
	{
		FNativeAccess::Close(PersistentContext.Context);
		PersistentContext = {};
	}
	ObjectLeases.Reset();
	RetainableObjects.Reset();
	const auto State = World.Pin();
	for (const auto& [Alias, Provider] : PlayerProviders)
	{
		FNativeAccess::Close(Provider.Context.Context);
		if (State && State->HasCurrentAPIRegistry())
		{
			State->APIRegistry->RevokeCaller(Provider.Caller);
		}
	}
	PlayerProviders.Reset();
}

bool FNativeExtension::OwnsContext(uint64 Context) const
{
	const auto State = World.Pin();
	const auto* Instance = Owner.Get();
	const auto* Caller = State && Instance ? State->Callers.Find(FObjectKey(Instance)) : nullptr;
	if (Caller && FNativeAccess::OwnsContext(Context, *Caller))
	{
		return true;
	}
	for (const auto& [Alias, Provider] : PlayerProviders)
	{
		if (Provider.Context.Context == Context)
		{
			return FNativeAccess::OwnsContext(Context, Provider.Caller);
		}
	}
	return false;
}

uint32 FNativeExtension::ResolveObjectAlias(uint32 Operation, FName Alias, FName Type, UMF_NativeObjectHandle& Out)
{
	const auto State = World.Pin();
	const auto* Instance = Owner.Get();
	auto* Current = State ? State->World.Get() : nullptr;
	if (!Instance || !Current || State->Phase != FModExtensionWorld::EPhase::Ready || Current->bIsTearingDown ||
	    !State->APIRegistry || !State->HasCurrentAPIRegistry())
	{
		return UMF_ExtensionNotReady;
	}
	++State->DispatchDepth;
	ON_SCOPE_EXIT
	{
		State->FinishDispatch();
	};
	if (Operation == UMF_NativeFindPlayerProvider)
	{
		return FindPlayerProvider(*State, *Instance, *Current, Alias, Type, Out);
	}

	const auto* Entry = State->FindObjectRule(*Instance, Alias, Type);
	if (!Entry)
	{
		return UMF_ExtensionDenied;
	}
	const FNativeObjectRule Rule = *Entry;
	FString Signature;
	State->APIRegistry->FindWorldType(Type, Signature);
	if (Signature.IsEmpty())
	{
		return UMF_ExtensionUnknown;
	}
	UObject* Object = Rule.Object.Get();
	if (Operation != UMF_NativeFindObject)
	{
		if (Rule.Class.IsNull() || (Operation == UMF_NativeCreateObject && !Rule.bCreate))
		{
			return UMF_ExtensionDenied;
		}
		UClass* Class = Rule.Class.TryLoadClass<UObject>();
		// Loading a class can reenter the host and close this World.
		if (State->Phase != FModExtensionWorld::EPhase::Ready || !State->HasCurrentAPIRegistry())
		{
			return UMF_ExtensionExpired;
		}
		const UClass* ViewClass = State->APIRegistry->FindWorldType(Type, Signature);
		if (!IsValid(Class) || !ViewClass || !Class->IsChildOf(ViewClass) ||
		    !Class->GetPathName().Equals(Rule.Class.ToString(), ESearchCase::CaseSensitive))
		{
			return UMF_ExtensionUnavailable;
		}
		if (Operation == UMF_NativeLoadClass)
		{
			return UMF_ExtensionOk;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
		    Class->IsChildOf(AActor::StaticClass()) || Class->IsChildOf(UActorComponent::StaticClass()))
		{
			return UMF_ExtensionDenied;
		}
		Object = NewObject<UObject>(Current, Class, NAME_None, RF_Transient);
	}
	// Object construction can also run game code before publishing a handle.
	if (!IsValid(Object) || State->Phase != FModExtensionWorld::EPhase::Ready || !State->HasCurrentAPIRegistry())
	{
		return UMF_ExtensionUnavailable;
	}
	const FObjectKey OwnerKey(Instance);
	const auto* Caller = State->Callers.Find(OwnerKey);
	if (!Caller)
	{
		const auto Created = State->FindOrCreateAPICaller(OwnerKey, Instance->GetModId());
		if (!Created.IsSuccess())
		{
			return EncodeStatus(Created.GetError());
		}
		Caller = Created.GetValue();
	}
	if (!PersistentContext.Context)
	{
		const auto Open = FNativeAccess::Open(*State->APIRegistry, *Caller, false);
		if (!Open.IsSuccess())
		{
			return EncodeStatus(Open.GetError());
		}
		PersistentContext = Open.GetValue();
	}
	auto View = State->APIRegistry->BindWorldObject(*Caller, *Object, Type, *Signature, Rule.bReadOnly,
	                                                Operation == UMF_NativeCreateObject);
	if (!View.IsSuccess())
	{
		return EncodeStatus(View.GetError());
	}
	auto Published = FNativeAccess::Publish(PersistentContext.Context, MoveTemp(View.GetValue()));
	if (!Published.IsSuccess())
	{
		return EncodeStatus(Published.GetError());
	}
	const auto Token = Published.GetValue();
	if (Rule.bRetain)
	{
		RetainableObjects.Add(Token);
	}
	Out = {PersistentContext.Context, Token};
	return UMF_ExtensionOk;
}

uint32 FNativeExtension::FindPlayerProvider(FModExtensionWorld& WorldState, const UModNativeExtensionInstance& Instance,
                                            UWorld& Current, FName Alias, FName Type, UMF_NativeObjectHandle& Out)
{
	const auto* Rule = WorldState.FindPlayerRule(Instance, Alias, Type);
	if (!Rule)
	{
		return UMF_ExtensionDenied;
	}
	auto* Player = Rule->Player.Get();
	const auto* FoundSignature = WorldState.APIRegistry->FindLocalPlayerSignature(Type);
	if (!Player || Player->GetWorld() != &Current || !FoundSignature)
	{
		return UMF_ExtensionUnavailable;
	}
	if (auto* Existing = PlayerProviders.Find(Alias))
	{
		if (FNativeAccess::OwnsContext(Existing->Context.Context, Existing->Caller))
		{
			Out = {Existing->Context.Context, Existing->Context.Scope};
			return UMF_ExtensionOk;
		}
		PlayerProviders.Remove(Alias);
	}
	if (PlayerProviders.Num() >= 64)
	{
		return UMF_ExtensionConflict;
	}
	const FString Signature = *FoundSignature;
	auto Provider = WorldState.OpenLocalPlayer(Player, Type, *Signature, Instance.GetModId());
	if (!Provider.IsSuccess())
	{
		return EncodeStatus(Provider.GetError());
	}
	auto& Bound = Provider.GetValue();
	Out = {Bound.Native.Context, Bound.Native.Scope};
	PlayerProviders.Add(Alias, {MoveTemp(Bound.Caller), Bound.Native});
	return UMF_ExtensionOk;
}

uint32 FNativeExtension::ManageReference(uint32 Operation, UMF_NativeObjectHandle Handle)
{
	if (Operation == UMF_NativeReleaseReference)
	{
		auto* Lease = Handle.Context == PersistentContext.Context ? ObjectLeases.Find(Handle.Object) : nullptr;
		if (!Lease)
		{
			return UMF_ExtensionExpired;
		}
		if (--Lease->Count == 0)
		{
			ObjectLeases.Remove(Handle.Object);
		}
		return UMF_ExtensionOk;
	}
	const auto State = World.Pin();
	if (!State || State->Phase != FModExtensionWorld::EPhase::Ready || !OwnsContext(Handle.Context))
	{
		return UMF_ExtensionExpired;
	}
	const auto Binding = FNativeAccess::ResolveAnyObject(Handle.Context, Handle.Object);
	if (!Binding.IsSuccess())
	{
		return EncodeStatus(Binding.GetError());
	}
	if (Operation == UMF_NativeValidateReference)
	{
		return UMF_ExtensionOk;
	}
	if (Handle.Context != PersistentContext.Context || !RetainableObjects.Contains(Handle.Object))
	{
		return UMF_ExtensionDenied;
	}
	const auto Object = FNativeAccess::ReadPayloadObject(Binding.GetValue());
	if (!Object.IsSuccess())
	{
		return EncodeStatus(Object.GetError());
	}
	if (auto* Lease = ObjectLeases.Find(Handle.Object))
	{
		if (Lease->Count == MAX_uint32)
		{
			return UMF_ExtensionConflict;
		}
		++Lease->Count;
	}
	else
	{
		if (ObjectLeases.Num() >= 256)
		{
			return UMF_ExtensionConflict;
		}
		ObjectLeases.Add(Handle.Object, {TStrongObjectPtr<UObject>(const_cast<UObject*>(Object.GetValue())), 1});
	}
	return UMF_ExtensionOk;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::ResolveObject(uint64_t Session, uint32_t Operation,
                                                            UMF_NativeString Alias, UMF_NativeString Type,
                                                            UMF_NativeObjectHandle* Out)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	FString AliasText, TypeText;
	if (!Out || Operation > UMF_NativeFindPlayerProvider || !ReadIdentifier(Alias, AliasText) ||
	    !ReadIdentifier(Type, TypeText))
	{
		return UMF_ExtensionInvalid;
	}
	*Out = {};
	const auto Extension = FindSession(Session);
	return Extension ? Extension->ResolveObjectAlias(Operation, FName(AliasText), FName(TypeText), *Out)
	                 : UMF_ExtensionExpired;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::Reference(uint64_t Session, uint32_t Operation,
                                                        UMF_NativeObjectHandle Object)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (Operation > UMF_NativeReleaseReference || !Object.Context || !Object.Object)
	{
		return UMF_ExtensionInvalid;
	}
	const auto Extension = FindSession(Session);
	return Extension ? Extension->ManageReference(Operation, Object) : UMF_ExtensionExpired;
}

uint32_t UMF_EXTENSION_CALL FNativeExtension::ObjectPath(uint64_t Session, UMF_NativeObjectHandle Object,
                                                         uint32_t Writable, char* Buffer, uint32_t Capacity,
                                                         uint32_t* OutSize)
{
	if (!IsInGameThread())
	{
		return UMF_ExtensionWrongThread;
	}
	if (Writable > 1 || !Buffer || !OutSize || Capacity > 4096)
	{
		return UMF_ExtensionInvalid;
	}
	*OutSize = 0;
	const auto Extension = FindSession(Session);
	if (!Extension || !Extension->OwnsContext(Object.Context))
	{
		return UMF_ExtensionExpired;
	}
	FString Path;
	if (!FNativeAccess::ReadSDKObjectPath(Object.Context, Object.Object, Writable != 0, Path))
	{
		return UMF_ExtensionUnavailable;
	}
	const FTCHARToUTF8 Bytes(*Path, Path.Len());
	const auto Size = static_cast<uint32>(Bytes.Length());
	if (Size > Capacity)
	{
		return UMF_ExtensionInvalid;
	}
	FMemory::Memcpy(Buffer, Bytes.Get(), Size);
	*OutSize = Size;
	return UMF_ExtensionOk;
}
} // namespace Mod::Extension
