// Copyright (c) 2026 Nelaric Contributors
// Prepares and drains each World plan while retaining its GameInstance session.
#include "ModExtensionWorld.h"
#include "ModGameInstanceSession.h"
#include "ModServiceDirectory.h"

#include "Serialization/JsonWriter.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "ModAPIHostSubsystem.h"
#include "ModBehavior.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "ModInstance.h"
#include "ModLoader.h"
#include "ModEnvironmentObjects.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/SoftObjectPtr.h"

DEFINE_LOG_CATEGORY(LogModExtensionWorld);

using namespace Mod::Extension;
using namespace Mod::Loader;
using Mod::API::EError;

FModExtensionWorld::FModExtensionWorld(UWorld& InWorld, uint64 InWorldId) : World(&InWorld), WorldId(InWorldId)
{
}

bool FModExtensionWorld::TryEnterService(const Mod::API::FCaller& Caller)
{
	const auto* Cleaning = CleanupOwner ? Callers.Find(CleanupOwner.GetValue()) : nullptr;
	if (Phase != EPhase::Ready && !(Phase == EPhase::Preparing && bBindingServices) &&
	    !(Cleaning && Cleaning->IsSameCaller(Caller)))
	{
		return false;
	}
	++DispatchDepth;
	return true;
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
	auto* Host = APIHostOwner.Get();
	if (!Host)
	{
		return FResult::Failure(EError::BindingExpired);
	}
	auto Caller = Host->CreateModCaller(*this, ModId);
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
	FString PreparedDigest = CalculateGameplayDigest();
	if (Phase != EPhase::Preparing || PreparedDigest.IsEmpty() ||
	    (!Policy.ExpectedGameplayDigest.IsEmpty() && Policy.ExpectedGameplayDigest != PreparedDigest))
	{
		OutError = TEXT("The prepared World does not match the expected gameplay plan.");
		Fail(EError::SignatureMismatch, OutError, bWorldEffectStarted);
		return false;
	}
	// No guest code runs between promoting the staged snapshots and the digest.
	for (const auto& Channel : Channels)
	{
		Channel.Value->Publish();
	}
	GameplayDigest = MoveTemp(PreparedDigest);
	Phase = EPhase::Ready;
	for (const auto& Mod : Mods)
	{
		for (const auto& Receiver : Mod.Receivers)
		{
			if (!Mod.Program->Notify(Receiver, this, TEXT("OnModWorldReady"), OutError))
			{
				Fail(EError::CallbackFailed, OutError, bWorldEffectStarted);
				return false;
			}
			if (Phase != EPhase::Ready)
			{
				OutError = TEXT("World closed during ready notification.");
				return false;
			}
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
	if (!InstantiateExtensions(*Current, Error) || !Session->Services->RegisterWorld(*this, Error) ||
	    !RegisterInstances(*Current, Error))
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
			if ((!Offer.Interface && (!APIRegistry || !APIRegistry->HasServiceType(Offer.TypeId, *Offer.Signature))) ||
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

const FModReceiver* FModExtensionWorld::FindReceiver(const UObject& Owner) const
{
	const auto* Index = Instances.Find(FObjectKey(&Owner));
	return Index ? Mods[*Index].Receivers.FindByPredicate([&Owner](const auto& Receiver)
	                                                      { return Receiver.Owner.Get() == &Owner; })
	             : nullptr;
}

uint64 FModExtensionWorld::FindProviderContext(UObject& Owner, uint64 Token) const
{
	const auto* Host = APIHostOwner.Get();
	auto* Instance = Cast<UModInstance>(&Owner);
	if (!Host || !Instance || !Owns(Owner))
	{
		return 0;
	}
	const auto* Providers = Host->ModCallers.Find(Instance);
	if (Providers)
	{
		for (const auto& Entry : *Providers)
		{
			const auto& Provider = Entry.Value;
			if (Entry.Key.Key.Get() == World.Get() &&
			    Mod::API::FNativeAccess::OwnsContext(Provider.Native.Context, Provider.Caller) &&
			    Mod::API::FNativeAccess::ResolveAnyObject(Provider.Native.Context, Token).IsSuccess())
			{
				return Provider.Native.Context;
			}
		}
	}
	return 0;
}

bool FModExtensionWorld::InstantiateExtensions(UWorld& Current, FString& Error)
{
	for (int32 Index = 0; Index < Mods.Num(); ++Index)
	{
		FMod& Mod = Mods[Index];
		Mod.Program = Session->Mods[Index];
		if (!Mod.Program)
		{
			continue;
		}
		TArray<FModReceiver> Behaviors;
		if (!Mod.Program->Activate(Mod::Env::EScope::World, WorldId, Current, Behaviors, Error))
		{
			Error = Mod.Package->ModId + TEXT(": ") + Error;
			return false;
		}
		Mod.bActivated = true;
		Mod.Receivers = Mod.Program->Persistent;
		Mod.Receivers.Append(MoveTemp(Behaviors));
		for (auto& Receiver : Mod.Receivers)
		{
			auto* Object = Receiver.Owner.Get();
			if (!IsValid(Object) || Phase != EPhase::Preparing || Instances.Contains(FObjectKey(Object)))
			{
				Error = Mod.Package->ModId + TEXT(": invalid or duplicate receiver during activation.");
				return false;
			}
			Instances.Add(FObjectKey(Object), Index);
			Receiver.Access = MakeShared<FModObjectAccess>(*this, *Object);
		}
	}
	return Phase == EPhase::Preparing;
}

bool FModExtensionWorld::RegisterInstances(UWorld& Current, FString& Error)
{
	for (auto& Mod : Mods)
	{
		for (auto& Receiver : Mod.Receivers)
		{
			const Mod::FScopedModWorld Scope(Receiver.Owner.Get(), &Current);
			++Mod.RegisteredInstances;
			for (const auto& Callback : Receiver.Info.Class.Callbacks)
			{
				if (!ChannelStage(Callback.Stage))
				{
					continue;
				}
				if (!RegisterCallback(Mod, Receiver, Callback, Error))
				{
					return false;
				}
				Receiver.Automatic.Add(Callback);
			}
			if (!Mod.Program->Notify(Receiver, this, TEXT("OnModRegister"), Error))
			{
				return false;
			}
			if (!PreparationRegistrationError.IsEmpty() || Phase != EPhase::Preparing)
			{
				Error = PreparationRegistrationError.IsEmpty() ? TEXT("World closed during extension registration.")
				                                               : PreparationRegistrationError;
				return false;
			}
		}
	}
	return true;
}

bool FModExtensionWorld::BindInstances(UWorld& Current, FString& Error)
{
	const TGuardValue Binding(bBindingServices, true);
	for (const auto& Mod : Mods)
	{
		for (const auto& Receiver : Mod.Receivers)
		{
			if (Current.bIsTearingDown || Phase != EPhase::Preparing)
			{
				Error = TEXT("World closed during extension binding.");
				return false;
			}
			if (!Mod.Program->Notify(Receiver, this, TEXT("OnModBind"), Error))
			{
				return false;
			}
		}
	}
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
	Writer->WriteValue(TEXT("policyVersion"), 1);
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
		Writer->WriteValue(TEXT("guid"), Package.ModId);
		Writer->WriteValue(TEXT("version"), Package.Version);
		const FString ReleaseId =
		    Policy.GameplayReleaseId ? Policy.GameplayReleaseId(Package) : Package.GameplayRelease.ReleaseId;
		if (ReleaseId.IsEmpty())
		{
			return {};
		}
		Writer->WriteValue(TEXT("release"), ReleaseId);
		Writer->WriteValue(TEXT("compatibility"), Package.GameplayRelease.CompatibilityDigest);
		Writer->WriteArrayStart(TEXT("implementations"));
		for (const auto& Receiver : Mod.Receivers)
		{
			const auto& Class = Receiver.Info.Class;
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("id"), Class.ClassId);
			Writer->WriteValue(TEXT("parent"), Class.ParentTypeId);
			Writer->WriteValue(TEXT("scope"), static_cast<int32>(Class.Scope));
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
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
		bool bGameInstance = false;
		FString ClassId;
	};
	TMap<FName, FGameplayService> ChosenServices;
	for (const FMod& Mod : Mods)
	{
		for (const FServiceOffer& Offer : Mod.Package->Extensions.Provides)
		{
			const FService Contract{Offer.Id, Offer.TypeId, Offer.Version, Offer.Signature, Offer.Permission};
			ChosenServices.Emplace(Offer.Id,
			                       FGameplayService{Mod.Package->ModId, Contract, Offer.bGameInstance, Offer.ClassId});
		}
	}
	for (const auto& [Id, Provider] : Services)
	{
		ChosenServices.FindOrAdd(Id, FGameplayService{Provider.ModId, Provider.Definition, false, {}});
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
		Writer->WriteValue(TEXT("scope"), Service.bGameInstance ? TEXT("GameInstance") : TEXT("World"));
		Writer->WriteValue(TEXT("type"), Contract.TypeId.ToString());
		Writer->WriteValue(TEXT("implementation"), Service.ClassId);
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

void FModExtensionWorld::CloseMod(FMod& Mod)
{
	for (int32 Entry = Mod.Receivers.Num() - 1; Entry >= 0; --Entry)
	{
		auto& Receiver = Mod.Receivers[Entry];
		UObject* Owner = Receiver.Owner.Get();
		if (IsValid(Owner) && Entry < Mod.RegisteredInstances && World.IsValid())
		{
			const TGuardValue Cleanup(CleanupOwner, TOptional<FObjectKey>(FObjectKey(Owner)));
			FString Error;
			if (!Mod.Program->Notify(Receiver, this, TEXT("OnModWorldClosing"), Error))
			{
				UE_LOG(LogModExtensionHost, Warning, TEXT("%s: %s"), *Mod.Package->ModId, *Error);
			}
		}
		if (auto* Lifecycle = Cast<UModInstance>(Owner))
		{
			if (auto* Current = World.Get())
			{
				if (auto* Host = APIHostOwner.Get())
				{
					Host->RevokeModCallers(*Lifecycle, Current);
				}
				Lifecycle->ClearExtensionWorldActions(*Current);
			}
			if (Receiver.Info.Class.Scope == Mod::Env::EScope::World)
			{
				Lifecycle->ReleaseExtensions(false);
			}
		}
		else if (auto* Behavior = Cast<UModBehavior>(Owner))
		{
			Behavior->ReleaseBehavior();
		}
		if (Receiver.Access)
		{
			Receiver.Access->Close();
		}
		ReleaseOwnerBinding(Owner);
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
	if (Session && Session->Services)
	{
		Session->Services->CloseWorld(WorldId);
	}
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
	// No live subscriptions, object leases or patch services can reach a retired executor.
	for (int32 Index = Mods.Num() - 1; Index >= 0; --Index)
	{
		auto& Mod = Mods[Index];
		if (Mod.bActivated)
		{
			Mod.Program->StopWorld(WorldId);
			Mod.bActivated = false;
		}
		Mod.Receivers.Reset();
	}
	Instances.Reset();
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
