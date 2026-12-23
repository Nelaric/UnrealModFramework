// Copyright (c) 2026 Nelaric Contributors
// ModEnv coordinates the game contract, executor lifetime and per-scope receivers for a pinned Mod.
#include "ModEnvironmentHost.h"
#include "ModEnvironmentAssets.h"
#include "ModSdkCallFrame.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModSdkBindings.h"
#include "ModServiceDirectory.h"
#include "ModExecutorLease.h"
#include "Misc/Paths.h"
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
FModLoadNotification DescribeLoad(const Loader::FMountedPackage& Package)
{
	FModLoadNotification Notice;
	Notice.ModId = Package.ModId;
	Notice.Version = Package.Version;
	// A pinned mounted package is a successful load. Only the loader knows
	// whether the package was already present during the startup scan.
	Notice.bSucceeded = true;
	const auto Results = Loader::IModLoaderModule::Get().GetStartupResults();
	if (const auto* Found = Results.FindByPredicate(
	        [&](const Loader::FLoadResult& Result)
	        {
		        return Result.IsSuccess() && Result.Package.ModId == Package.ModId &&
		               Result.Package.ArchiveSha256 == Package.ArchiveSha256;
	        }))
	{
		Notice.InputName = FPaths::GetCleanFilename(Found->Path);
		Notice.bAlreadyMounted = Found->bAlreadyMounted;
		Notice.bStartup = true;
	}
	return Notice;
}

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
	       Id.Equals(TEXT("OnModWorldReady"), ESearchCase::CaseSensitive);
}

bool IsPublishedParent(const Env::FClassDesc& Class, const API::FRegistry& Registry,
                       TConstArrayView<FDefinition> Definitions)
{
	if (Class.Entry.StartsWith(TEXT("/")))
	{
		return Env::FindParent(Class.ParentTypeId, Class.Scope) != nullptr;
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

Env::FClassDesc DescribeImplementation(const Loader::FModImplementation& Implementation)
{
	Env::FClassDesc Class;
	Class.ClassId = Implementation.ClassId;
	Class.ParentTypeId = Implementation.ParentTypeId;
	Class.Entry = Implementation.Entry;
	Class.Scope = Implementation.Scope == TEXT("World") ? Env::EScope::World : Env::EScope::GameInstance;
	Class.ExecutorId = Env::FExecutorId(Implementation.ExecutorId);
	return Class;
}

TArray<Env::FProgramFileView> BorrowFiles(const Loader::FMountedPackage& Package)
{
	TArray<Env::FProgramFileView> Files;
	Files.Reserve(Package.ProgramFiles.Num());
	for (const auto& File : Package.ProgramFiles)
	{
		Files.Add({Env::FExecutorId(File.ExecutorId), File.Path, File.Bytes});
	}
	return Files;
}

} // namespace

bool AdmitExecutors(const Loader::FMountedPackage& Package, FString& Error)
{
	TArray<Env::FClassDesc> Classes;
	for (const auto& Implementation : Package.Implementations)
	{
		auto& Class = Classes.Add_GetRef(DescribeImplementation(Implementation));
		for (const auto& Callback : Implementation.Callbacks)
		{
			Class.Callbacks.Add({Callback.OperationId, Callback.SignatureId, Callback.Stage});
		}
	}
	const auto Files = BorrowFiles(Package);
	const Env::FProgramView Program{
	    Package.ModId, Classes, Files, {Package.PackageRoot, {}, Package.AssetReferences.Entries}};
	return Env::Private::ValidatePrograms(Program, Error);
}

FModProgram::~FModProgram()
{
	Close();
}

bool FModProgram::Open(TSharedRef<const Loader::FMountedPackage> Lease, API::FRegistry& Registry,
                       const TOptional<TSet<FName>>& Grants, FString& Error)
{
	Package = Lease;
	SharedAssets = MakeShared<FModAssetAccess>();
	if (!SharedAssets->Activate(Lease->AssetReferences, {}, Error))
	{
		return false;
	}
	TArray<FDefinition> Definitions;
	FGeneratedRegistration::DescribeAll(Definitions);
	for (const auto& Implementation : Lease->Implementations)
	{
		auto& Class = Classes.Add_GetRef(DescribeImplementation(Implementation));
		if (!IsPublishedParent(Class, Registry, Definitions))
		{
			Error = Class.ClassId + TEXT(": invalid SDK parent or scope ") + Class.ParentTypeId;
			return false;
		}
		if (!ValidateCallbacks(Class, Implementation, *Lease, Registry, Definitions, Grants, Error))
		{
			return false;
		}
	}
	if (!ReadServiceContracts(*Lease, Registry, Classes, Error))
	{
		return false;
	}
	const auto Files = BorrowFiles(*Lease);
	const auto Notice = DescribeLoad(*Lease);
	const Env::FProgramAssets Assets{Lease->PackageRoot, Lease->PackageNames, Lease->AssetReferences.Entries};
	return Environment.Open({Lease->ModId, Classes, Files, Assets, &Notice}, *this, Error);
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
	const TGuardValue<const uint64*> ObjectContext(Env::Private::ActiveObjectContext, &Frame.Context);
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
	TArray<Env::FInstanceInfo> Activated;
	if (!Environment.Activate(Scope, ScopeId, Outer, Activated, Error))
	{
		return false;
	}
	for (auto& Info : Activated)
	{
		auto Assets = MakeShared<FModAssetAccess>();
		UObject* Owner = nullptr;
		if (Info.Class.Entry.StartsWith(TEXT("/")))
		{
			Owner = Info.Receiver.Get();
			const UClass* Parent = Env::FindParent(Info.Class.ParentTypeId, Scope);
			if (!IsValid(Owner) || Owner->GetOuter() != &Outer || !Parent ||
			    Owner->GetClass()->GetSuperClass() != Parent ||
			    !Owner->GetClass()->GetPathName().Equals(Info.Class.Entry, ESearchCase::CaseSensitive))
			{
				Owner = nullptr;
			}
		}
		else
		{
			// A VM only sees an opaque instance ID. UE registration tables still require an owner.
			Owner = NewObject<UModEnvironmentOwner>(&Outer);
		}
		TStrongObjectPtr<UObject> IdentityOwner(Owner);
		if (!Owner || !Assets->Activate(Package->AssetReferences, Info.Class.ClassId, Error))
		{
			if (!Owner)
			{
				Error = Info.Class.ClassId + TEXT(": missing or ambiguous activated receiver.");
			}
			for (auto& Entry : Out)
			{
				if (auto* Identity = Cast<UModInstance>(Entry.Owner.Get()))
				{
					Identity->ReleaseExtensions(false);
					Identity->ReleaseExtensionGameInstance();
				}
			}
			Out.Reset();
			Environment.Deactivate(Scope, ScopeId);
			return false;
		}
		if (auto* Instance = Cast<UModInstance>(Owner))
		{
			if (Scope == Env::EScope::World)
			{
				UModInstance::SetExtensionWorld(*Instance, *CastChecked<UWorld>(&Outer), Package->ModId);
			}
			else
			{
				Instance->SetExtensionGameInstance(Package->ModId);
			}
		}
		auto& Entry = Out.AddDefaulted_GetRef();
		Entry.Owner = MoveTemp(IdentityOwner);
		Entry.Assets = MoveTemp(Assets);
		Entry.Info = MoveTemp(Info);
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
	return true;
}

bool FModProgram::NotifyStarted(FString& Error)
{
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
	for (const auto& Receiver : Persistent)
	{
		// A persistent receiver survives this World. Drop its VM closures too,
		// without invoking a user completion after the World has closed.
		for (uint64 Ticket : Receiver.Assets->CancelWorld(ScopeId))
		{
			const uint64 Result[] = {Ticket, MAX_uint64};
			const Env::FCall Call{TEXT("AssetCancelled"),
			                      TEXT("umf.asset.v1"),
			                      TEXT("Asset"),
			                      {reinterpret_cast<const uint8*>(Result), sizeof(Result)}};
			FModCallFrame Frame{Receiver, nullptr, {}, Call, {}};
			Frame.bAssetDelivery = true;
			Env::FReply Reply;
			FString Error;
			if (!Dispatch(Frame, Reply, Error))
			{
				UE_LOG(LogModExtensionHost, Warning, TEXT("Asset cancellation failed: %s"), *Error);
			}
		}
	}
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
		if (auto* Identity = Cast<UModInstance>(Entry.Owner.Get()))
		{
			Identity->ReleaseExtensionGameInstance();
		}
	}
	Persistent.Reset();
	Environment.Close();
	SharedAssets.Reset();
	Classes.Reset();
	Package.Reset();
}
} // namespace Mod::Extension
