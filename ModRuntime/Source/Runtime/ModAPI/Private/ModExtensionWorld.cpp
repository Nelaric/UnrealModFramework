// Copyright (c) 2026 Nelaric Contributors
// Prepares and drains each World plan while retaining its GameInstance session.
#include "ModExtensionWorld.h"
#include "ModGameInstanceSession.h"

#include "Serialization/JsonWriter.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "ModAPIHostSubsystem.h"
#include "ModBehavior.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "ModInstance.h"
#include "ModLoader.h"
#include "ModNativeExtension.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/SoftObjectPtr.h"

DEFINE_LOG_CATEGORY(LogModExtensionWorld);

using namespace Mod::Extension;
using namespace Mod::Loader;
using Mod::API::EError;

FModExtensionWorld::FModExtensionWorld(UWorld& InWorld, uint64 InWorldId) : World(&InWorld), WorldId(InWorldId)
{
}

const TOptional<TSet<FName>>& FModExtensionWorld::GetGrantRestriction(const FString& ModId) const
{
	static const TOptional<TSet<FName>> NoGrants{TSet<FName>{}};
	const auto* Restriction = Session ? Session->GrantRestrictions.Find(ModId) : nullptr;
	return Restriction ? *Restriction : NoGrants;
}

bool FModExtensionWorld::HasGrant(const FString& ModId, FName Permission) const
{
	const auto& Grants = GetGrantRestriction(ModId);
	return Permission.IsNone() || !Grants.IsSet() || Grants->Contains(Permission);
}

bool FModExtensionWorld::HasCurrentAPIRegistry() const
{
	return APIHostOwner.IsValid() && APIHostOwner->GetRegistry() == APIRegistry;
}

TModResult<const Mod::API::FCaller*> FModExtensionWorld::FindOrCreateAPICaller(const FObjectKey& Owner,
                                                                               const FString& ModId)
{
	using FResult = TModResult<const Mod::API::FCaller*>;
	if (const auto* Caller = Callers.Find(Owner))
	{
		return FResult::Success(Caller);
	}
	auto Caller = APIRegistry->CreateCallerWithPermissions(APIScope, GetGrantRestriction(ModId));
	if (!Caller.IsSuccess())
	{
		return FResult::Failure(Caller.GetError());
	}
	return FResult::Success(&Callers.Add(Owner, MoveTemp(Caller.GetValue())));
}

void FModExtensionWorld::RecordFirstRegistrationFailure(TFunctionRef<FString()> Describe)
{
	if (PreparationRegistrationError.IsEmpty())
	{
		PreparationRegistrationError = Describe();
	}
}

TModResult<Mod::API::FLocalPlayerCaller> FModExtensionWorld::OpenLocalPlayer(ULocalPlayer* Player, FName TypeId,
                                                                             const TCHAR* Signature,
                                                                             const FString& ModId) const
{
	return APIHostOwner->OpenLocalPlayerWithPermissions(Player, TypeId, Signature, GetGrantRestriction(ModId));
}

bool FModExtensionWorld::Owns(const UObject& Instance) const
{
	const UWorld* Current = World.Get();
	return Current && Instance.GetWorld() == Current && Instances.Contains(FObjectKey(&Instance));
}

const FNativeObjectRule* FModExtensionWorld::FindObjectRule(const UObject& Owner, FName Alias, FName Type) const
{
	const auto* Rule = Policy.NativeObjects.Find(Alias);
	const int32* Index = Instances.Find(FObjectKey(&Owner));
	return Index && Rule && Rule->TypeId == Type && !Rule->Permission.IsNone() &&
	               HasGrant(Mods[*Index].Package->ModId, Rule->Permission)
	           ? Rule
	           : nullptr;
}

const FNativePlayerRule* FModExtensionWorld::FindPlayerRule(const UObject& Owner, FName Alias, FName Type) const
{
	const auto* Rule = Policy.NativePlayers.Find(Alias);
	const int32* Index = Instances.Find(FObjectKey(&Owner));
	return Index && Rule && Rule->TypeId == Type && !Rule->Permission.IsNone() &&
	               HasGrant(Mods[*Index].Package->ModId, Rule->Permission)
	           ? Rule
	           : nullptr;
}

bool FModExtensionWorld::SelectPackages(UModAPIHostSubsystem& Host, FString& Error)
{
	IModLoaderModule& Loader = IModLoaderModule::Get();
	if (Loader.IsRestartRequired())
	{
		Error = TEXT("Restart the process before preparing another World.");
		return false;
	}
	auto Selection = Policy.Selection;
	if (!Selection.Enabled && !Policy.EnabledMods.IsEmpty())
	{
		Selection.Enabled = Policy.EnabledMods;
	}
	if (!Host.StartExtensionSession(Selection, Policy.Grants, Error))
	{
		return false;
	}
	Session = Host.ExtensionSession;
	for (const auto& Package : Session->Packages)
	{
		Mods.AddDefaulted_GetRef().Package = Package;
	}
	return true;
}

const FDefinition* FModExtensionWorld::FindDefinition(FName Id) const
{
	if (const auto* Channel = Channels.Find(Id))
	{
		return &(*Channel)->GetDefinition();
	}
	return CompatibleHooks.Find(Id);
}

bool FModExtensionWorld::RestrictInheritedSource(const FDefinition& Definition, FName TypeId, FString& OutSignature,
                                                 FHandler& Handler) const
{
	const auto ChildPath = APIRegistry ? APIRegistry->FindBlueprintWorldType(TypeId, OutSignature) : FSoftClassPath{};
	const FSoftClassPath& BasePath =
	    Definition.BlueprintClass.IsNull() ? Definition.NativeSourceClass : Definition.BlueprintClass;
	if (ChildPath.IsNull() || BasePath.IsNull() || ChildPath == BasePath)
	{
		return false;
	}
	Handler.MatchesSource =
	    [Child = TSoftClassPtr<UObject>(ChildPath), Base = TSoftClassPtr<UObject>(BasePath)](const UObject& Source)
	{
		const UClass* ChildClass = Child.Get();
		const UClass* BaseClass = Base.Get();
		return ChildClass && BaseClass && ChildClass->IsChildOf(BaseClass) && Source.IsA(ChildClass);
	};
	return true;
}

TSharedPtr<FChannel> FModExtensionWorld::FindChannel(FName Id) const
{
	if (const auto* Channel = Channels.Find(Id))
	{
		return *Channel;
	}
	const auto* Alias = CompatibleHooks.Find(Id);
	return Alias ? Channels.FindRef(Alias->DispatchId) : nullptr;
}

bool FModExtensionWorld::InstallDefinitions(TArray<FDefinition> Definitions, FString& Error)
{
	Channels.Reset();
	CompatibleHooks.Reset();
	for (FDefinition& Definition : Definitions)
	{
		if (Definition.Id.IsNone() || FindDefinition(Definition.Id))
		{
			Error = TEXT("Invalid or duplicate extension ID: ") + Definition.Id.ToString();
			return false;
		}
		if (Definition.Scalar == EScalar::Projected &&
		    (!Definition.Payload.Prepare() ||
		     (Definition.Payload.IsObject() &&
		      (!APIRegistry ||
		       !APIRegistry->HasServiceType(Definition.Payload.TypeId, *Definition.Payload.Signature)))))
		{
			Error = TEXT("The reflected extension payload does not match its generated contract: ") +
			        Definition.Id.ToString();
			return false;
		}
		const FName Id = Definition.Id;
		if (Definition.Kind == EKind::Hook)
		{
			const FString Prefix = Id.ToString() + TEXT(".");
			Definition.ModifyInputsPermission = FName(Prefix + TEXT("ModifyInputs"));
			Definition.CancelPermission = FName(Prefix + TEXT("Cancel"));
			Definition.ModifyResultPermission = FName(Prefix + TEXT("ModifyResult"));
		}
		if (Definition.DispatchId.IsNone())
		{
			Channels.Add(Id, MakeShared<FChannel>(MoveTemp(Definition)));
		}
		else
		{
			CompatibleHooks.Add(Id, MoveTemp(Definition));
		}
	}
	for (const auto& [Id, Alias] : CompatibleHooks)
	{
		const auto* Target = Channels.Find(Alias.DispatchId);
		if (!Target || Alias.Kind != EKind::Hook || (*Target)->GetDefinition().Kind != EKind::Hook ||
		    (*Target)->GetDefinition().Scalar != Alias.Scalar)
		{
			Error = TEXT("Invalid target for compatible Hook ID: ") + Id.ToString();
			return false;
		}
	}
	return true;
}

bool FModExtensionWorld::Prepare(FWorldPolicy&& InPolicy, FString& OutError)
{
	Policy = MoveTemp(InPolicy);
	Phase = EPhase::Preparing;
	++DispatchDepth;
	ON_SCOPE_EXIT
	{
		FinishDispatch();
	};
	if (!BuildPlan(OutError))
	{
		Fail(EError::NotReady, OutError,
		     bWorldEffectStarted || Mod::Loader::IModLoaderModule::Get().IsRestartRequired());
		return false;
	}
	GameplayDigest = CalculateGameplayDigest();
	if (Phase != EPhase::Preparing || GameplayDigest.IsEmpty() ||
	    (!Policy.ExpectedGameplayDigest.IsEmpty() && Policy.ExpectedGameplayDigest != GameplayDigest))
	{
		OutError = TEXT("The prepared World does not match the expected gameplay plan.");
		Fail(EError::SignatureMismatch, OutError, bWorldEffectStarted);
		return false;
	}
	Phase = EPhase::Ready;
	for (const auto& Mod : Mods)
	{
		if (Mod.Native && !Mod.Native->NotifyWorldReady(OutError))
		{
			Fail(EError::CallbackFailed, OutError, bWorldEffectStarted);
			return false;
		}
		if (Phase != EPhase::Ready)
		{
			OutError = TEXT("World closed during native ready notification.");
			return false;
		}
	}
	UE_LOG(LogModExtensionHost, Display,
	       TEXT("World extension plan is ready: %d mods, %d channels, %d content IDs, %d patches, %d services."),
	       Mods.Num(), Channels.Num(), Contents.Num(), Applied.Num(), Services.Num());
	return true;
}

bool FModExtensionWorld::BuildPlan(FString& Error)
{
	UWorld* Current = World.Get();
	auto* Game = Current ? Current->GetGameInstance() : nullptr;
	auto* APIHost = Game ? Game->GetSubsystem<UModAPIHostSubsystem>() : nullptr;
	if (!APIHost || !SelectPackages(*APIHost, Error))
	{
		if (Error.IsEmpty())
		{
			Error = TEXT("The World has no game-instance extension host.");
		}
		return false;
	}
	if (Phase != EPhase::Preparing || !IsValid(Current) || Current->bIsTearingDown)
	{
		Error = TEXT("The World closed during GameInstance Mod startup.");
		return false;
	}
	APIRegistry = APIHost->GetRegistry();
	APIHostOwner = APIHost;
	if (APIRegistry)
	{
		const auto Scope = APIHost->FindOrOpenWorldScope(Current);
		if (!Scope.IsSuccess())
		{
			Error = TEXT("Could not open the extension World scope.");
			return false;
		}
		APIScope = Scope.GetValue();
	}
	TArray<FDefinition> Definitions;
	FGeneratedRegistration::DescribeAll(Definitions);
	if (!InstallDefinitions(MoveTemp(Definitions), Error))
	{
		return false;
	}
	if (!CheckPackageContracts(Error))
	{
		return false;
	}
	auto ValidatePreparation = MoveTemp(Policy.ValidatePreparation);
	if ((ValidatePreparation && !ValidatePreparation(Error)) || Phase != EPhase::Preparing || !ResolveContent(Error) ||
	    !PreparePatches(Error))
	{
		return false;
	}
	if (Phase != EPhase::Preparing)
	{
		Error = TEXT("World closed while extension resources were preparing.");
		return false;
	}
	if (auto StageSavedState = MoveTemp(Policy.StageSavedState))
	{
		TGuardValue<bool> StagingSave(bStagingSavedState, true);
		if (!StageSavedState(Error) || Phase != EPhase::Preparing)
		{
			return false;
		}
	}
	if (!InstantiateExtensions(*Current, *Game, Error) || !RegisterInstances(*Current, Error))
	{
		return false;
	}
	if (!ValidateServices(Error, EServiceCheck::BeforePatches))
	{
		return false;
	}
	if (!RefreshSnapshots(Error))
	{
		return false;
	}
	if (!Policy.ExpectedGameplayDigest.IsEmpty() &&
	    Patches.ContainsByPredicate([](const FPatch& Patch)
	                                { return Patch.Definition.Operation != EWorldPatchOperation::RegisterData; }))
	{
		const FString PlannedDigest = CalculateGameplayDigest();
		if (Phase != EPhase::Preparing || PlannedDigest != Policy.ExpectedGameplayDigest)
		{
			Error = TEXT("The planned World does not match the expected gameplay digest.");
			Fail(EError::SignatureMismatch, Error);
			return false;
		}
	}
	if (!ApplyPatches(true, Error) || !ValidateServices(Error))
	{
		return false;
	}
	if (!BindInstances(*Current, Error))
	{
		return false;
	}
	if (!ValidateServices(Error) || (bSubscriptionsNeedPublishing && !RefreshSnapshots(Error)))
	{
		return false;
	}
	if (Phase != EPhase::Preparing)
	{
		Error = TEXT("World closed before the extension plan could be published.");
		return false;
	}
	return true;
}

bool FModExtensionWorld::CheckPackageContracts(FString& Error) const
{
	for (const auto& Mod : Mods)
	{
		const auto& Package = Mod.Package;
		for (const FServiceOffer& Offer : Package->Extensions.Provides)
		{
			if (!APIRegistry || !APIRegistry->HasServiceType(Offer.TypeId, *Offer.Signature) ||
			    !HasGrant(Package->ModId, Offer.Permission))
			{
				Error = Package->ModId + TEXT(": unavailable service interface or grant ") + Offer.Id.ToString();
				return false;
			}
		}
		for (const auto& Requirement : Package->Extensions.Contracts)
		{
			const auto* Definition = FindDefinition(Requirement.Id);
			if (!Definition || Definition->Signature != Requirement.Signature)
			{
				Error = Package->ModId + TEXT(": incompatible extension ") + Requirement.Id.ToString();
				return false;
			}
		}
	}
	return true;
}

bool FModExtensionWorld::InstantiateExtensions(UWorld& Current, UGameInstance& Game, FString& Error)
{
	for (int32 Index = 0; Index < Mods.Num(); ++Index)
	{
		FMod& Mod = Mods[Index];
		if (!Mod.Package->Extensions.bDeclared)
		{
			continue;
		}
		const auto& Persistent = Session->Mods[Index];
		for (const auto& Object : Persistent.Objects)
		{
			UObject* Instance = Object.Lifecycle.Get();
			if (!Instance)
			{
				Instance = NewObject<UModBehavior>(&Current, Object.Class.Get());
			}
			if (!IsValid(Instance) || Phase != EPhase::Preparing)
			{
				Error = Mod.Package->ModId + TEXT(": Mod object could not be prepared.");
				return false;
			}
			Instances.Add(FObjectKey(Instance), Index);
			Mod.Instances.Emplace(Instance);
		}
		if (Persistent.Native)
		{
			auto* Instance = NewObject<UModNativeExtensionInstance>(&Game);
			UModInstance::SetExtensionWorld(*Instance, Current, Mod.Package->ModId);
			Instances.Add(FObjectKey(Instance), Index);
			Mod.NativeOwner.Reset(Instance);
			Mod.Native = MakeShared<FNativeExtension>();
			if (!Mod.Native->Open(*Mod.Package, Persistent.Native.ToSharedRef(), *Instance, AsShared(), Error))
			{
				return false;
			}
		}
	}
	return true;
}

bool FModExtensionWorld::RegisterInstances(UWorld& Current, FString& Error)
{
	for (FMod& Mod : Mods)
	{
		for (const auto& Instance : Mod.Instances)
		{
			++Mod.RegisteredInstances;
			if (auto* Lifecycle = Cast<UModInstance>(Instance.Get()))
			{
				const Mod::FScopedModWorld Scope(Lifecycle, &Current);
				Lifecycle->RegisterExtensions();
			}
			else
			{
				CastChecked<UModBehavior>(Instance.Get())->RegisterBehavior();
			}
			if (!PreparationRegistrationError.IsEmpty())
			{
				Error = PreparationRegistrationError;
				return false;
			}
			if (Phase != EPhase::Preparing)
			{
				Error = TEXT("World closed during extension registration.");
				return false;
			}
		}
	}
	return true;
}

bool FModExtensionWorld::BindInstances(UWorld& Current, FString& Error)
{
	bBindingServices = true;
	for (const FMod& Mod : Mods)
	{
		for (const auto& Instance : Mod.Instances)
		{
			if (auto* Lifecycle = Cast<UModInstance>(Instance.Get()))
			{
				const Mod::FScopedModWorld Scope(Lifecycle, &Current);
				Lifecycle->BindExtensions();
			}
			if (Phase != EPhase::Preparing)
			{
				Error = TEXT("World closed during extension binding.");
				return false;
			}
		}
	}
	bBindingServices = false;
	if (!PreparationRegistrationError.IsEmpty())
	{
		Error = PreparationRegistrationError;
		return false;
	}
	return true;
}

FString FModExtensionWorld::CalculateGameplayDigest() const
{
	FString Canonical;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Canonical);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("policyVersion"), 0);
	if (const auto* Current = World.Get())
	{
		Writer->WriteValue(TEXT("world"), UWorld::RemovePIEPrefix(Current->GetOutermost()->GetName()));
	}
	Writer->WriteArrayStart(TEXT("packages"));
	for (const FMod& Mod : Mods)
	{
		const auto& Package = *Mod.Package;
		Writer->WriteObjectStart();
		// Keep legacy plans byte-compatible and distinguish GUIDs from equally spelled legacy IDs.
		Writer->WriteValue(Package.Guid.IsValid() ? TEXT("guid") : TEXT("id"), Package.ModId);
		Writer->WriteValue(TEXT("version"), Package.Version);
		const FString ReleaseId =
		    Policy.GameplayReleaseId ? Policy.GameplayReleaseId(Package) : Package.GameplayRelease.ReleaseId;
		if (ReleaseId.IsEmpty())
		{
			return {};
		}
		Writer->WriteValue(TEXT("release"), ReleaseId);
		Writer->WriteValue(TEXT("compatibility"), Package.GameplayRelease.CompatibilityDigest);
		if (const auto& Restriction = GetGrantRestriction(Package.ModId); Restriction.IsSet())
		{
			TArray<FName> Grants = Restriction->Array();
			Grants.Sort(FNameLexicalLess());
			Writer->WriteArrayStart(TEXT("grants"));
			for (const FName Grant : Grants)
			{
				Writer->WriteValue(Grant.ToString().ToLower());
			}
			Writer->WriteArrayEnd();
		}
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();

	TArray<FName> ChannelIds;
	Channels.GetKeys(ChannelIds);
	ChannelIds.Sort(FNameLexicalLess());
	Writer->WriteArrayStart(TEXT("channels"));
	for (const FName Id : ChannelIds)
	{
		const auto& Channel = Channels.FindChecked(Id);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("id"), Id.ToString().ToLower());
		Writer->WriteValue(TEXT("signature"), Channel->GetDefinition().Signature);
		TArray<FString> Order;
		Channel->DescribeOrder(Order);
		Writer->WriteValue(TEXT("order"), Order);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();

	TArray<FContentKey> Keys;
	Contents.GetKeys(Keys);
	Keys.Sort(
	    [](const FContentKey& Left, const FContentKey& Right)
	    { return Left.Key == Right.Key ? Left.Value.LexicalLess(Right.Value) : Left.Key.LexicalLess(Right.Key); });
	Writer->WriteArrayStart(TEXT("content"));
	for (const auto& Key : Keys)
	{
		const auto& Choice = Contents.FindChecked(Key);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("slot"), Key.Key.ToString().ToLower());
		Writer->WriteValue(TEXT("id"), Key.Value.ToString().ToLower());
		Writer->WriteValue(TEXT("status"), static_cast<int32>(Choice.Status));
		Writer->WriteValue(TEXT("mod"), Choice.ModId);
		Writer->WriteValue(TEXT("asset"), Choice.Path.ToString());
		Writer->WriteValue(TEXT("fallback"), Choice.bUsedFallback);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();

	/// Service identity included in the World compatibility digest.
	struct FGameplayService
	{
		FString ProviderModId;
		FService Contract;
	};
	TMap<FName, FGameplayService> ChosenServices;
	for (const FMod& Mod : Mods)
	{
		for (const FServiceOffer& Offer : Mod.Package->Extensions.Provides)
		{
			const FService Contract{Offer.Id, Offer.TypeId, Offer.Version, Offer.Signature, Offer.Permission};
			ChosenServices.Emplace(Offer.Id, FGameplayService{Mod.Package->ModId, Contract});
		}
	}
	for (const auto& [Id, Provider] : Services)
	{
		ChosenServices.FindOrAdd(Id, FGameplayService{Provider.ModId, Provider.Definition});
	}
	TArray<FName> ServiceIds;
	ChosenServices.GetKeys(ServiceIds);
	ServiceIds.Sort(FNameLexicalLess());
	Writer->WriteArrayStart(TEXT("services"));
	for (const FName Id : ServiceIds)
	{
		const auto& Service = ChosenServices.FindChecked(Id);
		const auto& Contract = Service.Contract;
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("id"), Id.ToString().ToLower());
		Writer->WriteValue(TEXT("mod"), Service.ProviderModId);
		Writer->WriteValue(TEXT("version"), Contract.Version);
		Writer->WriteValue(TEXT("signature"), Contract.Signature);
		Writer->WriteValue(TEXT("permission"),
		                   Contract.Permission.IsNone() ? FString() : Contract.Permission.ToString().ToLower());
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();

	Writer->WriteArrayStart(TEXT("patches"));
	for (const FPatch& Patch : Patches)
	{
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("id"), Patch.Definition.Id.ToString().ToLower());
		Writer->WriteValue(TEXT("mod"), Patch.ModId);
		Writer->WriteValue(TEXT("anchor"), Patch.Definition.Anchor.ToString().ToLower());
		Writer->WriteValue(TEXT("operation"), static_cast<int32>(Patch.Definition.Operation));
		Writer->WriteValue(TEXT("actorClass"), Patch.Definition.ActorClass.ToString());
		Writer->WriteValue(TEXT("componentClass"), Patch.Definition.ComponentClass.ToString());
		Writer->WriteValue(TEXT("dataId"), Patch.Definition.DataId.ToString().ToLower());
		Writer->WriteValue(TEXT("dataAsset"), Patch.Definition.DataAsset.ToString());
		Writer->WriteValue(TEXT("dependencies"), Patch.RequiredPatches);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	return Writer->Close() ? HashPackagePlan(Canonical) : FString();
}

void FModExtensionWorld::Fail(EError Error, FString Detail, bool bRestartRequired)
{
	if (Failure.Error == EError::None || (bRestartRequired && !Failure.bRestartRequired))
	{
		Failure = {Error, MoveTemp(Detail), bRestartRequired};
	}
	Phase = EPhase::Draining;
	if (bRestartRequired)
	{
		IModLoaderModule::Get().RequireRestart(Failure.Detail);
	}
	Drain();
}

void FModExtensionWorld::Stop()
{
	if (Phase != EPhase::Closed)
	{
		Phase = EPhase::Draining;
		Drain();
	}
}

void FModExtensionWorld::ReleaseOwnerBinding(UObject* Instance)
{
	if (HasCurrentAPIRegistry() && Instance)
	{
		if (auto* Caller = Callers.Find(FObjectKey(Instance)))
		{
			APIRegistry->RevokeCaller(*Caller);
		}
	}
	if (Instance)
	{
		Instances.Remove(FObjectKey(Instance));
	}
}

void FModExtensionWorld::CloseMod(const FMod& Mod)
{
	if (Mod.Native)
	{
		Mod.Native->Close();
		if (Mod.NativeOwner)
		{
			Mod.NativeOwner->ReleaseExtensions(false);
			ReleaseOwnerBinding(Mod.NativeOwner.Get());
		}
	}
	for (int32 Entry = Mod.Instances.Num() - 1; Entry >= 0; --Entry)
	{
		const auto& Instance = Mod.Instances[Entry];
		if (auto* Lifecycle = Cast<UModInstance>(Instance.Get()))
		{
			if (UWorld* Current = World.Get())
			{
				const Mod::FScopedModWorld Scope(Lifecycle, Current);
				if (Entry < Mod.RegisteredInstances)
				{
					TGuardValue<TOptional<FObjectKey>> Owner(CleanupOwner,
					                                         TOptional<FObjectKey>(FObjectKey(Lifecycle)));
					Lifecycle->ExecuteOnModWorldClosing();
				}
				if (auto* Host = APIHostOwner.Get())
				{
					Host->RevokeModCallers(*Lifecycle, Current);
				}
				Lifecycle->ClearExtensionWorldActions(*Current);
			}
		}
		else if (auto* Behavior = Cast<UModBehavior>(Instance.Get()))
		{
			Behavior->ReleaseBehavior();
		}
		ReleaseOwnerBinding(Instance.Get());
	}
	for (auto Entry = Services.CreateIterator(); Entry; ++Entry)
	{
		if (Entry.Value().PatchIndex == INDEX_NONE && Entry.Value().ModId == Mod.Package->ModId)
		{
			Entry.RemoveCurrent();
		}
	}
}

void FModExtensionWorld::Drain()
{
	if (Phase == EPhase::Closed || DispatchDepth || bReleasingWorldResources)
	{
		return;
	}
	TGuardValue<bool> Guard(bReleasingWorldResources, true);
	Phase = EPhase::Draining;
	bBindingServices = false;
	QueuedEvents.Reset();
	Channels.Reset();
	CompatibleHooks.Reset();
	BlueprintCalls.Reset();
	for (int32 Index = Mods.Num() - 1; Index >= 0; --Index)
	{
		CloseMod(Mods[Index]);
	}
	for (const auto& Entry : NativeCallers)
	{
		Mod::API::FNativeAccess::Close(Entry.Value.Context);
	}
	NativeCallers.Reset();
	for (const auto& Entry : BehaviorPlayerCallers)
	{
		Mod::API::FNativeAccess::Close(Entry.Value.Context.Context);
		if (HasCurrentAPIRegistry())
		{
			APIRegistry->RevokeCaller(Entry.Value.Caller);
		}
	}
	BehaviorPlayerCallers.Reset();
	RevertPatches();
	PatchData.Reset();
	Patches.Reset();
	Contents.Reset();
	PendingContent.Reset();
	LoadingContent.Reset();
	ContentLeases.Reset();
	Callers.Reset();
	Services.Reset();
	Mods.Reset();
	Session.Reset();
	Anchors.Reset();
	RemovedAnchors.Reset();
	Phase = EPhase::Closed;
	if (Failure.Error != EError::None)
	{
		UE_LOG(LogModExtensionWorld, Error, TEXT("%s"), *Failure.Detail);
		auto Handler = MoveTemp(FailureHandler);
		Handler.ExecuteIfBound(Failure);
	}
}
