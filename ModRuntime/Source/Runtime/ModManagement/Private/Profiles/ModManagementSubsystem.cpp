// Copyright (c) 2026 Nelaric Contributors
/** @file ModManagementSubsystem.cpp
 * @brief Implements the ModManagement GameInstance and Blueprint API.
 */
#include "ModManagementSubsystem.h"
#include "Async/Async.h"
#include "Engine/GameInstance.h"
#include "ModImportTask.h"
#include "UObject/StrongObjectPtr.h"

#include "ModAPIHostSubsystem.h"
#include "ModProfiles.h"
#include "ProfileRuntime.h"
#include "Subsystems/SubsystemCollection.h"

namespace Mod::Management::Profiles
{
namespace
{
FModManagementResult ProfilesDisabled()
{
	return {EModManagementStatus::Disabled, TEXT("The game disabled named profiles.")};
}

FModManagementResult VersionsDisabled()
{
	return {EModManagementStatus::Disabled, TEXT("The game disabled version management.")};
}

FModManagementResult PacksDisabled()
{
	return {EModManagementStatus::Disabled, TEXT("The game disabled mod packs.")};
}

FModManagementResult UnknownProfile(const FString& Name)
{
	return {EModManagementStatus::NotFound, TEXT("Unknown profile: ") + Name};
}

// During discovery, absent unpinned preferences remain available for a
// future reinstall. Explicit profile switches must report those omissions
// before replacing the player's current selection.
FModManagementResult CheckProfileItems(const FModProfile& Profile, const TArray<FModInstallation>& Installed)
{
	const bool bAllowLocal = Mod::Distribution::GetSettings().bEnableLocalModPlacement;
	for (const auto& Entry : Profile.Mods)
	{
		if (Entry.bEnabled &&
		    !Installed.ContainsByPredicate(
		        [&](const auto& Item)
		        { return Item.Guid == Entry.Guid && CanSelect(Item, Runtime().HostPolicy.Selection, bAllowLocal); }))
		{
			return {EModManagementStatus::NotFound, ModKey(Entry.Guid) + TEXT(": profile item is unavailable.")};
		}
	}
	return {};
}

FModManagementResult SaveNewProfile(UModManagementSubsystem& Owner, FModProfile Profile, EChange Change)
{
	FStore Updated = Store();
	const auto Added = Updated.Add(MoveTemp(Profile));
	if (Added.Status != EModManagementStatus::Success)
	{
		return Added;
	}
	if (Change == EChange::Activate)
	{
		Updated.ActiveName = Updated.Profiles.Last().Name;
	}
	return Runtime().Commit(Owner, MoveTemp(Updated), Change);
}

FModManagementResult SaveLock(UModManagementSubsystem& Owner, FGuid Guid, const FString& Version)
{
	FStore Updated = Store();
	EditEntry(Updated.Profiles[Updated.ActiveIndex()], Guid).PinnedVersion = Version;
	return Runtime().Commit(Owner, MoveTemp(Updated), EChange::Activate);
}
} // namespace
} // namespace Mod::Management::Profiles

using namespace Mod::Management::Profiles;

UModImportTask* UModManagementSubsystem::ImportMod(const FString& ModPath)
{
	UModImportTask* Task = UModImportTask::ImportMod(ModPath);
	// Activate retains the task until its terminal event. Bridge only the deferred start here.
	AsyncTask(ENamedThreads::GameThread, [Pending = TStrongObjectPtr<UModImportTask>(Task)]() { Pending->Activate(); });
	return Task;
}

void UModManagementSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UModAPIHostSubsystem>();
	Runtime().Attach(*this);
}

void UModManagementSubsystem::Deinitialize()
{
	Runtime().Detach(*this);
	Super::Deinitialize();
}

TArray<FModInstallation> UModManagementSubsystem::GetInstalledMods() const
{
	return Mod::Management::GetInstallations();
}

TArray<FModInstallation> UModManagementSubsystem::GetSelectedMods() const
{
	return Mod::Management::GetSelectedInstallations();
}

FModRuntimeState UModManagementSubsystem::GetModState(FGuid Guid) const
{
	FModRuntimeState State;
	if (!Guid.IsValid())
	{
		return State;
	}
	State.Guid = Guid;
	State.bInstalled = GetInstalledMods().ContainsByPredicate([Guid](const auto& Item) { return Item.Guid == Guid; });
	const auto& Preferences = Store();
	const auto& Profile = Preferences.Profiles[Preferences.ActiveIndex()];
	const auto* Entry = FindEntry(Profile, Guid);
	State.bEnabled = Entry ? Entry->bEnabled : State.bInstalled && Profile.bEnableByDefault;
	State.PinnedVersion = Mod::Management::GetPinnedVersions().FindRef(Guid);
	const FString Id = ModKey(Guid);
	if (const auto* Selected = Runtime().Desired.Find(Id))
	{
		State.SelectedVersion = Selected->Package.Version;
	}
	for (const auto& Package : Mod::Loader::IModLoaderModule::Get().GetMountedPackages())
	{
		if (Package.Guid == Guid)
		{
			State.LoadedVersion = Package.Version;
			break;
		}
	}
	State.bPendingRestart =
	    Runtime().Draining.Contains(Id) || (IsRestartRequired() && State.LoadedVersion != State.SelectedVersion);
	return State;
}

bool UModManagementSubsystem::GetContentPreparationProgress(int32& Completed, int32& Total) const
{
	const auto Progress = Mod::Loader::IModLoaderModule::Get().GetContentPreparationProgress();
	Completed = Progress.Completed;
	Total = Progress.Total;
	return Progress.IsPending();
}

FModManagementResult UModManagementSubsystem::GetLastActivationResult() const
{
	if (Mod::Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsSessionPending())
	{
		return {EModManagementStatus::Busy, TEXT("Preparing the selected Mod assets.")};
	}
	return Runtime().LastResult;
}

bool UModManagementSubsystem::IsRestartRequired() const
{
	return Runtime().LastResult.Status == EModManagementStatus::PendingRestart ||
	       Mod::Loader::IModLoaderModule::Get().IsRestartRequired();
}

FModManagementResult UModManagementSubsystem::SetModEnabled(FGuid Guid, bool bEnabled)
{
	return SetModsEnabled({Guid}, bEnabled);
}

FModManagementResult UModManagementSubsystem::SetModsEnabled(const TArray<FGuid>& Guids, bool bEnabled)
{
	if (Guids.IsEmpty())
	{
		return {EModManagementStatus::InvalidInput, TEXT("Select at least one installed mod.")};
	}
	const auto Installed = GetInstalledMods();
	const bool bAllowLocal = Mod::Distribution::GetSettings().bEnableLocalModPlacement;
	FStore Updated = Store();
	auto& Profile = Updated.Profiles[Updated.ActiveIndex()];
	for (const FGuid& Guid : Guids)
	{
		if (!Guid.IsValid())
		{
			return {EModManagementStatus::InvalidInput, TEXT("A mod selection must contain valid GUIDs.")};
		}
		const bool bAvailable = Installed.ContainsByPredicate(
		    [&](const auto& Item) {
			    return Item.Guid == Guid && (!bEnabled || CanSelect(Item, Runtime().HostPolicy.Selection, bAllowLocal));
		    });
		if (!bAvailable && (bEnabled || !FindEntry(Profile, Guid)))
		{
			return {EModManagementStatus::NotFound, ModKey(Guid) + TEXT(": no eligible installation.")};
		}
		EditEntry(Profile, Guid).bEnabled = bEnabled;
	}
	return Runtime().Commit(*this, MoveTemp(Updated), EChange::Activate);
}

FModManagementResult UModManagementSubsystem::UninstallMod(FGuid Guid, const FString& Version)
{
	return Runtime().Remove(*this, Guid, Version);
}

FModManagementResult UModManagementSubsystem::PinVersion(FGuid Guid, const FString& Version)
{
	const auto Settings = Mod::Distribution::GetSettings();
	if (!Settings.bEnableVersionManagement)
	{
		return VersionsDisabled();
	}
	if (!Guid.IsValid() || Version.IsEmpty())
	{
		return {EModManagementStatus::InvalidInput, TEXT("A GUID and an exact version are required.")};
	}
	const auto& Host = Runtime().HostPolicy.Selection;
	if (const FString* Pin = Host.Archives.Find(ModKey(Guid)); Pin && *Pin != Version)
	{
		return {EModManagementStatus::Conflict, TEXT("The host requires version ") + *Pin};
	}
	const bool bAvailable = GetInstalledMods().ContainsByPredicate(
	    [&](const auto& Item) {
		    return Item.Guid == Guid && Item.Version == Version &&
		           CanSelect(Item, Host, Settings.bEnableLocalModPlacement);
	    });
	if (!bAvailable)
	{
		return {EModManagementStatus::NotFound, TEXT("The requested release is not available.")};
	}
	return SaveLock(*this, Guid, Version);
}

FModManagementResult UModManagementSubsystem::UnpinVersion(FGuid Guid)
{
	if (!Mod::Distribution::GetSettings().bEnableVersionManagement)
	{
		return VersionsDisabled();
	}
	const auto& Preferences = Store();
	const auto* Entry = FindEntry(Preferences.Profiles[Preferences.ActiveIndex()], Guid);
	if (!Entry || Entry->PinnedVersion.IsEmpty())
	{
		return {EModManagementStatus::NotFound, TEXT("The active profile has no lock for this mod.")};
	}
	return SaveLock(*this, Guid, FString());
}

FModManagementResult UModManagementSubsystem::RollbackVersion(FGuid Guid)
{
	const auto Settings = Mod::Distribution::GetSettings();
	if (!Settings.bEnableVersionManagement)
	{
		return VersionsDisabled();
	}
	const auto* Current = Guid.IsValid() ? Runtime().Desired.Find(ModKey(Guid)) : nullptr;
	if (!Current)
	{
		return {EModManagementStatus::NotFound, TEXT("The active profile has no selected version for this mod.")};
	}
	TArray<FString> Older;
	for (const auto& Item : GetInstalledMods())
	{
		if (Item.Guid == Guid && IsNewer(Current->Package.Version, Item.Version) &&
		    CanSelect(Item, Runtime().HostPolicy.Selection, Settings.bEnableLocalModPlacement))
		{
			Older.AddUnique(Item.Version);
		}
	}
	Older.Sort(IsNewer);
	FModManagementResult Result{EModManagementStatus::NotFound, TEXT("No older version is installed.")};
	for (const auto& Version : Older)
	{
		// A rejected plan has no side effects. Stop on the first accepted
		// lock, including a deferred activation or a post-commit failure.
		Result = SaveLock(*this, Guid, Version);
		if (Result.Status != EModManagementStatus::InvalidPlan)
		{
			break;
		}
	}
	return Result;
}

TArray<FModProfile> UModManagementSubsystem::GetProfiles() const
{
	const auto& Preferences = Store();
	if (!Mod::Distribution::GetSettings().bEnableProfiles)
	{
		return {Preferences.Profiles[Preferences.ActiveIndex()]};
	}
	return Preferences.Profiles;
}

FString UModManagementSubsystem::GetActiveProfileName() const
{
	const auto& Preferences = Store();
	return Preferences.Profiles[Preferences.ActiveIndex()].Name;
}

FModManagementResult UModManagementSubsystem::CreateProfile(const FString& Name)
{
	if (!Mod::Distribution::GetSettings().bEnableProfiles)
	{
		return ProfilesDisabled();
	}
	FModProfile Profile;
	Profile.Name = Name;
	return SaveNewProfile(*this, MoveTemp(Profile), EChange::SaveOnly);
}

FModManagementResult UModManagementSubsystem::CloneProfile(const FString& Source, const FString& Name)
{
	if (!Mod::Distribution::GetSettings().bEnableProfiles)
	{
		return ProfilesDisabled();
	}
	const int32 Index = Store().Find(Source);
	if (Index == INDEX_NONE)
	{
		return UnknownProfile(Source);
	}
	FModProfile Profile = Store().Profiles[Index];
	Profile.Name = Name;
	return SaveNewProfile(*this, MoveTemp(Profile), EChange::SaveOnly);
}

FModManagementResult UModManagementSubsystem::DeleteProfile(const FString& Name)
{
	if (!Mod::Distribution::GetSettings().bEnableProfiles)
	{
		return ProfilesDisabled();
	}
	FStore Updated = Store();
	const int32 Index = Updated.Find(Name);
	if (Index == INDEX_NONE)
	{
		return UnknownProfile(Name);
	}
	if (Index == Updated.ActiveIndex() || Name.Equals(TEXT("Default"), ESearchCase::IgnoreCase))
	{
		return {EModManagementStatus::Conflict, TEXT("Keep Default and the current profile. Switch profiles first.")};
	}
	Updated.Profiles.RemoveAt(Index);
	return Runtime().Commit(*this, MoveTemp(Updated), EChange::SaveOnly);
}

FModManagementResult UModManagementSubsystem::SetLoadOrder(const TArray<FGuid>& OrderedGuids)
{
	if (OrderedGuids.Num() > 128)
	{
		return {EModManagementStatus::InvalidInput, TEXT("The requested order exceeds the session limit.")};
	}
	FStore Updated = Store();
	auto& Profile = Updated.Profiles[Updated.ActiveIndex()];
	for (auto& Entry : Profile.Mods)
	{
		Entry.Order = INDEX_NONE;
	}
	TSet<FGuid> Seen;
	for (const FGuid& Id : OrderedGuids)
	{
		if (!Id.IsValid() || Seen.Contains(Id))
		{
			return {EModManagementStatus::InvalidInput, TEXT("Each load-order entry must be a distinct Mod GUID.")};
		}
		EditEntry(Profile, Id).Order = Seen.Num();
		Seen.Add(Id);
	}
	return Runtime().Commit(*this, MoveTemp(Updated), EChange::Activate);
}

FModManagementResult UModManagementSubsystem::SetModSettings(FGuid Guid, const FString& Settings)
{
	if (!Guid.IsValid() || Settings.Len() > 65536)
	{
		return {EModManagementStatus::InvalidInput, TEXT("Invalid Mod GUID or oversized settings.")};
	}
	FStore Updated = Store();
	EditEntry(Updated.Profiles[Updated.ActiveIndex()], Guid).Settings = Settings;
	return Runtime().Commit(*this, MoveTemp(Updated), EChange::SaveOnly);
}

FString UModManagementSubsystem::GetModSettings(FGuid Guid) const
{
	const auto& Current = Store();
	const auto* Entry = FindEntry(Current.Profiles[Current.ActiveIndex()], Guid);
	return Entry ? Entry->Settings : FString();
}

FModManagementResult UModManagementSubsystem::ValidateProfile(const FString& Name) const
{
	const int32 Index = Store().Find(Name);
	if (Index == INDEX_NONE)
	{
		return UnknownProfile(Name);
	}
	if (!Mod::Distribution::GetSettings().bEnableProfiles && Index != Store().ActiveIndex())
	{
		return ProfilesDisabled();
	}
	const auto Installed = GetInstalledMods();
	const auto& Profile = Store().Profiles[Index];
	const auto Available = CheckProfileItems(Profile, Installed);
	if (Available.Status != EModManagementStatus::Success)
	{
		return Available;
	}
	FPlan Plan;
	return Resolve(Installed, Profile, Runtime().HostPolicy.Selection, Plan);
}

FModManagementResult UModManagementSubsystem::SwitchProfile(const FString& Name)
{
	if (!Mod::Distribution::GetSettings().bEnableProfiles)
	{
		return ProfilesDisabled();
	}
	FStore Updated = Store();
	const int32 Index = Updated.Find(Name);
	if (Index == INDEX_NONE)
	{
		return UnknownProfile(Name);
	}
	const auto Available = CheckProfileItems(Updated.Profiles[Index], GetInstalledMods());
	if (Available.Status != EModManagementStatus::Success)
	{
		return Available;
	}
	Updated.ActiveName = Updated.Profiles[Index].Name;
	return Runtime().Commit(*this, MoveTemp(Updated), EChange::Activate);
}

FModManagementResult UModManagementSubsystem::ApplyChanges()
{
	return Runtime().Apply(*this);
}

FModManagementResult UModManagementSubsystem::ExportProfile(const FString& Name, FString& OutJson) const
{
	OutJson.Reset();
	if (!Mod::Distribution::GetSettings().bEnableProfiles)
	{
		return ProfilesDisabled();
	}
	const int32 Index = Store().Find(Name);
	return Index == INDEX_NONE ? UnknownProfile(Name) : EncodeProfile(Store().Profiles[Index], OutJson);
}

FModManagementResult UModManagementSubsystem::ImportProfile(const FString& Json, const FString& Name)
{
	if (!Mod::Distribution::GetSettings().bEnableProfiles)
	{
		return ProfilesDisabled();
	}
	FModProfile Profile;
	const auto Decoded = DecodeProfile(Json, Profile);
	if (Decoded.Status != EModManagementStatus::Success)
	{
		return Decoded;
	}
	if (!Name.IsEmpty())
	{
		Profile.Name = Name;
	}
	return SaveNewProfile(*this, MoveTemp(Profile), EChange::SaveOnly);
}

FModManagementResult UModManagementSubsystem::ExportModPack(FString& OutJson) const
{
	OutJson.Reset();
	if (!Mod::Distribution::GetSettings().bEnableModPacks)
	{
		return PacksDisabled();
	}
	FPlan Plan;
	const auto Result = ResolveActive(Store(), GetInstalledMods(), Plan);
	if (Result.Status != EModManagementStatus::Success)
	{
		return Result;
	}
	return EncodePack(GetActiveProfileName(), Plan.Selected(), OutJson);
}

FModManagementResult UModManagementSubsystem::ImportModPack(const FString& Json, const FString& Name,
                                                            TArray<FModPackItem>& OutMissing)
{
	OutMissing.Reset();
	const auto Settings = Mod::Distribution::GetSettings();
	if (!Settings.bEnableModPacks)
	{
		return PacksDisabled();
	}
	if (!Settings.bEnableProfiles)
	{
		return ProfilesDisabled();
	}
	if (!Settings.bEnableVersionManagement)
	{
		return VersionsDisabled();
	}
	FModProfile Profile;
	const auto Decoded = DecodePack(Json, GetInstalledMods(), Profile, OutMissing);
	if (Decoded.Status != EModManagementStatus::Success)
	{
		return Decoded;
	}
	if (!Name.IsEmpty())
	{
		Profile.Name = Name;
	}
	return SaveNewProfile(*this, MoveTemp(Profile), EChange::Activate);
}
