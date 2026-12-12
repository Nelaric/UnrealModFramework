// Copyright (c) 2026 Nelaric Contributors
// ModEnv coordinates the game contract, executor lifetime and per-scope receivers for a pinned Mod.
#include "ModEnvironmentHost.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "ModExecutorModules.h"
#include "ModBehavior.h"
#include "ModExtensionWorld.h"
#include "ModInstance.h"
#include "ModEnvironmentObjects.h"

namespace Mod::Extension
{
TOptional<EStage> ChannelStage(const FString& Stage)
{
	if (Stage == TEXT("Event"))
	{
		return EStage::Event;
	}
	if (Stage == TEXT("Pre"))
	{
		return EStage::Pre;
	}
	if (Stage == TEXT("On"))
	{
		return EStage::On;
	}
	if (Stage == TEXT("Post"))
	{
		return EStage::Post;
	}
	return {};
}

namespace
{
bool IsLifecycle(const Env::FCallbackDesc& Callback, const Env::FClassDesc& Class)
{
	if (Class.Scope != Env::EScope::GameInstance ||
	    !Callback.Stage.Equals(TEXT("Lifecycle"), ESearchCase::CaseSensitive) ||
	    !Callback.SignatureId.Equals(TEXT("umf.lifecycle.v1"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	const FString& Id = Callback.OperationId;
	return Id.Equals(TEXT("OnModLoadCompleted"), ESearchCase::CaseSensitive) ||
	       Id.Equals(TEXT("OnModRegister"), ESearchCase::CaseSensitive) ||
	       Id.Equals(TEXT("OnModBind"), ESearchCase::CaseSensitive) ||
	       Id.Equals(TEXT("OnModWorldClosing"), ESearchCase::CaseSensitive) ||
	       Id.Equals(TEXT("OnModBeforeUnload"), ESearchCase::CaseSensitive) ||
	       (Class.Kind == Env::EExecutorKind::Wasm && Id.Equals(TEXT("OnModWorldReady"), ESearchCase::CaseSensitive));
}

bool IsPublishedParent(const Env::FClassDesc& Class, const API::FRegistry& Registry,
                       TConstArrayView<FDefinition> Definitions)
{
	if (Class.Kind == Env::EExecutorKind::Blueprint)
	{
		const auto* Blueprint = Env::IBlueprintRuntime::Find();
		return Blueprint && Blueprint->FindParent(Class.ParentTypeId, Class.Scope);
	}
	if (Class.Scope == Env::EScope::GameInstance)
	{
		return Class.ParentTypeId == UModInstance::StaticClass()->GetPathName();
	}
	FString Signature;
	const FName Parent(*Class.ParentTypeId);
	Registry.FindWorldType(Parent, Signature);
	if (!Signature.IsEmpty())
	{
		return true;
	}
	// A channel-only SDK parent has no API table. Its identity is the
	// published source path and cannot be used to acquire an object view.
	return Definitions.ContainsByPredicate(
	    [&](const FDefinition& Definition)
	    {
		    return Definition.SourceTypeId.IsNone() && !Definition.NativeSourceClass.IsNull() &&
		           Definition.NativeSourceClass.ToString().Equals(Class.ParentTypeId, ESearchCase::CaseSensitive);
	    });
}

bool HasPublishedSource(const API::FRegistry& Registry, const FDefinition& Definition, FName Parent)
{
	if (Definition.SourceTypeId == Parent ||
	    (Definition.SourceTypeId.IsNone() && !Definition.NativeSourceClass.IsNull() &&
	     FName(*Definition.NativeSourceClass.ToString()) == Parent))
	{
		return true;
	}
	// The generated SDK may inherit an operation from a narrower, published game view.
	FString Signature;
	const FSoftClassPath Derived = Registry.FindBlueprintWorldType(Parent, Signature);
	const auto& Base = Definition.BlueprintClass.IsNull() ? Definition.NativeSourceClass : Definition.BlueprintClass;
	if (Derived.IsNull() || Base.IsNull() || Derived == Base)
	{
		return false;
	}
	const auto* DerivedClass = Derived.TryLoadClass<UObject>();
	const auto* BaseClass = Base.TryLoadClass<UObject>();
	return DerivedClass && BaseClass && DerivedClass->IsChildOf(BaseClass);
}

bool ValidateCallbacks(Env::FClassDesc& Class, const Loader::FModImplementation& Implementation,
                       const Loader::FMountedPackage& Package, const API::FRegistry& Registry,
                       TConstArrayView<FDefinition> Definitions, const TOptional<TSet<FName>>& Grants, FString& Error)
{
	const auto Granted = [&Grants](FName Id) { return Id.IsNone() || !Grants || Grants->Contains(Id); };
	TSet<TPair<FName, EStage>> Channels;
	TSet<FString> Lifecycle;
	for (const auto& Entry : Implementation.Callbacks)
	{
		Env::FCallbackDesc Callback{Entry.OperationId, Entry.SignatureId, Entry.Stage};
		if (IsLifecycle(Callback, Class) && !Lifecycle.Contains(Callback.OperationId))
		{
			Lifecycle.Add(Callback.OperationId);
		}
		else
		{
			const auto Stage = ChannelStage(Entry.Stage);
			const FDefinition* Definition = Definitions.FindByPredicate(
			    [&](const FDefinition& Item) { return Item.Id.ToString() == Entry.OperationId; });
			if (!Stage || Class.Scope != Env::EScope::World || !Definition ||
			    !Definition->Signature.Equals(Entry.SignatureId, ESearchCase::CaseSensitive) ||
			    !SupportsStage(*Definition, *Stage) || !Granted(Definition->Permission) ||
			    !Package.Extensions.Contracts.ContainsByPredicate(
			        [&](const auto& Contract)
			        { return Contract.Id == Definition->Id && Contract.Signature == Entry.SignatureId; }) ||
			    !HasPublishedSource(Registry, *Definition, FName(*Class.ParentTypeId)))
			{
				Error = Class.ClassId + TEXT(": undeclared or incompatible callback ") + Entry.OperationId +
				        TEXT(" / ") + Entry.Stage;
				return false;
			}
			const FName Id = Definition->DispatchId.IsNone() ? Definition->Id : Definition->DispatchId;
			const TPair<FName, EStage> Key(Id, *Stage);
			if (Channels.Contains(Key) ||
			    (*Stage == EStage::On && (!EnumHasAnyFlags(Definition->Operations, EOperation::Wrap) ||
			                              !Granted(FName(*(Entry.OperationId + TEXT(".Wrap")))))))
			{
				Error = Class.ClassId + TEXT(": duplicate or unauthorized callback ") + Entry.OperationId;
				return false;
			}
			Channels.Add(Key);
		}
		Class.Callbacks.Add(MoveTemp(Callback));
	}
	return true;
}

bool IsPackageClass(const Loader::FMountedPackage& Package, const FString& Path)
{
	FString Asset, Name;
	return !Package.PackageRoot.IsEmpty() && Path.StartsWith(Package.PackageRoot, ESearchCase::CaseSensitive) &&
	       Path.Split(TEXT("."), &Asset, &Name) && FPackageName::IsValidTextForLongPackageName(Asset) &&
	       Name == FPackageName::GetShortName(Asset) + TEXT("_C") && Package.PackageNames.Contains(FName(*Asset));
}
} // namespace

FModProgram::~FModProgram()
{
	Close();
}

bool FModProgram::Open(TSharedRef<const Loader::FMountedPackage> Lease, API::FRegistry& Registry,
                       const TOptional<TSet<FName>>& Grants, FString& Error)
{
	Package = Lease;
	TArray<FDefinition> Definitions;
	FGeneratedRegistration::DescribeAll(Definitions);
	TSet<FString> Ids;
	TSet<FString> Entries;
	bool bHasWasm = false;
	for (const auto& Implementation : Lease->Implementations)
	{
		if (Implementation.ClassId.IsEmpty() || Ids.Contains(Implementation.ClassId) ||
		    Implementation.ParentTypeId.IsEmpty() || Implementation.ParentTypeId.Len() >= NAME_SIZE ||
		    Implementation.Entry.IsEmpty() || Entries.Contains(Implementation.Entry) ||
		    (Implementation.Scope != TEXT("World") && Implementation.Scope != TEXT("GameInstance")) ||
		    (Implementation.ExecutorKind != TEXT("Wasm") && Implementation.ExecutorKind != TEXT("Blueprint")))
		{
			Error = TEXT("Invalid or duplicate Mod implementation: ") + Implementation.ClassId;
			return false;
		}
		Ids.Add(Implementation.ClassId);
		Entries.Add(Implementation.Entry);
		auto& Class = Classes.AddDefaulted_GetRef();
		Class.ClassId = Implementation.ClassId;
		Class.ParentTypeId = Implementation.ParentTypeId;
		Class.Entry = Implementation.Entry;
		Class.Scope = Implementation.Scope == TEXT("World") ? Env::EScope::World : Env::EScope::GameInstance;
		Class.Kind =
		    Implementation.ExecutorKind == TEXT("Wasm") ? Env::EExecutorKind::Wasm : Env::EExecutorKind::Blueprint;
		bHasWasm |= Class.Kind == Env::EExecutorKind::Wasm;
		if (!IsPublishedParent(Class, Registry, Definitions))
		{
			Error = Class.ClassId + TEXT(": invalid SDK parent or scope for ") + Class.ParentTypeId;
			return false;
		}
		if (Class.Kind == Env::EExecutorKind::Blueprint && !IsPackageClass(*Lease, Class.Entry))
		{
			Error = Class.ClassId + TEXT(": invalid Blueprint package entry ") + Class.Entry;
			return false;
		}
		if (!ValidateCallbacks(Class, Implementation, *Lease, Registry, Definitions, Grants, Error))
		{
			return false;
		}
	}
	if (bHasWasm != Lease->HasWasmExtension())
	{
		Error = TEXT("WASM bytes and implementation declarations disagree.");
		return false;
	}
	return Environment.Open({Lease->ModId, Classes, Lease->WasmCode}, *this, Error);
}

bool FModProgram::IsSubscriptionActive(const Env::FEventSubscription& Subscription) const
{
	const auto* State = Active ? Active->State : nullptr;
	if (!State || State->EnvironmentFrame != Active || Active->Subscription != &Subscription ||
	    State->WorldId != Subscription.WorldId || State->Phase != FModExtensionWorld::EPhase::Ready ||
	    !State->World.IsValid() || State->World->bIsTearingDown || !State->HasCurrentAPIRegistry() ||
	    !State->APIRegistry || !Active->Source.IsValid() || Active->Source->GetWorld() != State->World.Get())
	{
		return false;
	}
	const auto& Receiver = Active->Receiver;
	return Receiver.Info.InstanceId == Subscription.InstanceId && Receiver.Access &&
	       Receiver.Access->OwnsSubscription(Subscription);
}

bool FModProgram::Dispatch(FModCallFrame& Frame, Env::FReply& Reply, FString& Error)
{
	Reply = {};
	const auto& Receiver = Frame.Receiver;
	if (!IsInGameThread() || !Package || !IsValid(Receiver.Owner.Get()) ||
	    (Frame.State && !Frame.State->World.IsValid()))
	{
		Error = TEXT("Expired Mod receiver or World.");
		return false;
	}
	const FScopedModWorld WorldScope(Receiver.Owner.Get(), Frame.State ? Frame.State->World.Get() : nullptr);
	const TGuardValue Guard(Active, &Frame);
	FModCallFrame* NoWorld = nullptr;
	const TGuardValue Current(Frame.State ? Frame.State->EnvironmentFrame : NoWorld, &Frame);
	if (!Environment.Dispatch(Receiver.Info.InstanceId, Frame.Call, Reply, Error, Frame.Subscription))
	{
		Reply = {};
		return false;
	}
	return true;
}

bool FModProgram::Notify(const FModReceiver& Receiver, FModExtensionWorld* State, const TCHAR* Operation,
                         FString& Error)
{
	const auto* Callback = Receiver.Info.Class.Callbacks.FindByPredicate(
	    [Operation](const auto& Item) { return Item.Stage == TEXT("Lifecycle") && Item.OperationId == Operation; });
	if (!Callback)
	{
		return true;
	}
	const Env::FCall Call{Callback->OperationId, Callback->SignatureId, Callback->Stage, {}};
	FModCallFrame Frame{Receiver, State, {}, Call, {}};
	Env::FReply Reply;
	if (!Dispatch(Frame, Reply, Error))
	{
		return false;
	}
	if (Reply.Action != Env::ECallbackAction::Continue || !Reply.Output.IsEmpty())
	{
		Error = FString(Operation) + TEXT(": lifecycle callbacks cannot return a value.");
		return false;
	}
	return true;
}

bool FModProgram::Activate(Env::EScope Scope, uint64 ScopeId, UObject& Outer, TArray<FModReceiver>& Out, FString& Error)
{
	Out.Reset();
	const auto* Blueprint = Env::IBlueprintRuntime::Find();
	TUniquePtr<Env::IBlueprintActivation> Binding;
	if (Blueprint &&
	    Classes.ContainsByPredicate([Scope](const Env::FClassDesc& Class)
	                                { return Class.Kind == Env::EExecutorKind::Blueprint && Class.Scope == Scope; }))
	{
		Binding = Blueprint->BeginActivation(Outer);
	}
	TArray<Env::FInstanceInfo> Activated;
	if (!Environment.Activate(Scope, ScopeId, Activated, Error))
	{
		return false;
	}
	for (auto& Info : Activated)
	{
		UObject* Owner = nullptr;
		if (Info.Class.Kind == Env::EExecutorKind::Blueprint)
		{
			Owner = Binding ? Binding->FindInstance(Info.InstanceId) : nullptr;
			const UClass* Parent = Blueprint ? Blueprint->FindParent(Info.Class.ParentTypeId, Scope) : nullptr;
			if (!IsValid(Owner) || Owner->GetOuter() != &Outer || !Parent ||
			    Owner->GetClass()->GetSuperClass() != Parent ||
			    !Owner->GetClass()->GetPathName().Equals(Info.Class.Entry, ESearchCase::CaseSensitive))
			{
				Owner = nullptr;
			}
		}
		else
		{
			// The owner is an inert game-side identity for existing caller and
			// subscription tables. WASM never receives the UObject.
			auto* Identity = NewObject<UModEnvironmentOwner>(&Outer);
			if (Scope == Env::EScope::World)
			{
				UModInstance::SetExtensionWorld(*Identity, *CastChecked<UWorld>(&Outer), Package->ModId);
			}
			else
			{
				Identity->SetExtensionGameInstance(Package->ModId);
			}
			Owner = Identity;
		}
		if (!Owner)
		{
			Error = Info.Class.ClassId + TEXT(": missing or ambiguous activated Blueprint owner.");
			for (auto& Entry : Out)
			{
				if (auto* Identity = Cast<UModEnvironmentOwner>(Entry.Owner.Get()))
				{
					Identity->ReleaseExtensions(false);
					Identity->ReleaseExtensionGameInstance();
				}
			}
			Out.Reset();
			Environment.Deactivate(Scope, ScopeId);
			return false;
		}
		Out.Emplace_GetRef(Owner).Info = MoveTemp(Info);
	}
	return true;
}

bool FModProgram::Start(UGameInstance& Game, uint64 ScopeId, FString& Error)
{
	if (!Activate(Env::EScope::GameInstance, ScopeId, Game, Persistent, Error))
	{
		return false;
	}
	SessionId = ScopeId;
	for (const auto& Receiver : Persistent)
	{
		++Started;
		if (!Notify(Receiver, nullptr, TEXT("OnModLoadCompleted"), Error))
		{
			return false;
		}
	}
	return true;
}

void FModProgram::StopWorld(uint64 ScopeId)
{
	Environment.Deactivate(Env::EScope::World, ScopeId);
}

void FModProgram::Close()
{
	if (!Package)
	{
		return;
	}
	FString Error;
	while (Started > 0)
	{
		if (!Notify(Persistent[--Started], nullptr, TEXT("OnModBeforeUnload"), Error))
		{
			UE_LOG(LogModExtensionHost, Warning, TEXT("%s: %s"), *Package->ModId, *Error);
		}
	}
	if (SessionId)
	{
		Environment.Deactivate(Env::EScope::GameInstance, SessionId);
		SessionId = 0;
	}
	for (auto& Entry : Persistent)
	{
		if (auto* Identity = Cast<UModEnvironmentOwner>(Entry.Owner.Get()))
		{
			Identity->ReleaseExtensionGameInstance();
		}
	}
	Persistent.Reset();
	Environment.Close();
	Classes.Reset();
	Package.Reset();
}
} // namespace Mod::Extension
