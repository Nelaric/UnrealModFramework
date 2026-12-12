// Copyright (c) 2026 Nelaric Contributors
/** @file ModMultiplayerPreflight.cpp
 * @brief Compares side-specific requirements with mounted, installed and legacy save state.
 */
#include "ModMultiplayerSubsystem.h"

#include "Containers/Set.h"
#include "Engine/GameInstance.h"
#include "Misc/ConfigCacheIni.h"
#include "ModDistributionSettings.h"
#include "ModExtensionSave.h"
#include "ModLoader.h"
#include "ModManagementSubsystem.h"
#include "ModProfiles.h"
#include "ModProvider.h"

namespace Mod::Management::Multiplayer
{
/// One consistent game-thread view of the local profile. A peer has no trusted disk state.
struct FLocalInventory
{
	TMap<FGuid, TArray<FString>> Installed;
	TMap<FGuid, FString> Selected;
	TMap<FGuid, FString> Pins;
};

bool AllowsSource(const TArray<FString>& Names, const FString& Name)
{
	return Names.IsEmpty() || Names.ContainsByPredicate(
	                               [&Name](const FString& Allowed) { return Name.Equals(Allowed, ESearchCase::IgnoreCase); });
}

TArray<FName> ResolveProviders(const FModMultiplayerManifest& Manifest)
{
	TArray<FString> LocalNames;
	GConfig->GetArray(TEXT("ModManagement"), TEXT("MultiplayerAllowedProviders"), LocalNames, GGameIni);
	const FName Preferred = Distribution::GetSettings().DefaultProvider;
	TArray<FName> Result;
	for (const FName Provider : Distribution::GetEnabledProviders())
	{
		// Compare wire names as strings. Only the local registry supplies FNames and endpoints.
		const FString Name = Provider.ToString();
		if (!AllowsSource(LocalNames, Name) || !AllowsSource(Manifest.AllowedProviders, Name) ||
		    !Distribution::Supports(Provider, EModProviderOperation::Download))
		{
			continue;
		}
		if (Provider == Preferred)
		{
			Result.Insert(Provider, 0);
		}
		else
		{
			Result.Add(Provider);
		}
	}
	return Result;
}

bool AppliesTo(EModMultiplayerRequirement Requirement, EModMultiplayerRole Role)
{
	return (Requirement != EModMultiplayerRequirement::ServerOnly || Role == EModMultiplayerRole::Server) &&
	       (Requirement != EModMultiplayerRequirement::ClientOnly || Role == EModMultiplayerRole::Client);
}

bool MatchesVersion(const FString& Version, const FString& Expected)
{
	return !Version.IsEmpty() && (Expected.IsEmpty() || Version == Expected);
}

void DescribeLocalDifference(const FLocalInventory& Local, const FString& Version, bool bRestartRequired,
                             FModMultiplayerDifference& Difference)
{
	const FGuid Guid = Difference.Mod.Guid;
	Difference.InstalledVersions = Local.Installed.FindRef(Guid);
	Difference.PinnedVersion = Local.Pins.FindRef(Guid);
	if (!Difference.PinnedVersion.IsEmpty() && Version != Difference.PinnedVersion)
	{
		Difference.Issue = EModMultiplayerIssue::VersionLocked;
		return;
	}

	const bool bInstalled = Version.IsEmpty() ? !Difference.InstalledVersions.IsEmpty()
	                                          : Difference.InstalledVersions.Contains(Version);
	if (bInstalled)
	{
		const bool bSelected = MatchesVersion(Local.Selected.FindRef(Guid), Version);
		Difference.Issue = bRestartRequired && bSelected ? EModMultiplayerIssue::PendingRestart
		                                                : EModMultiplayerIssue::Inactive;
		return;
	}

	Difference.bNeedsDownload = true;
	if (!Difference.InstalledVersions.IsEmpty())
	{
		Difference.Issue = EModMultiplayerIssue::VersionMismatch;
	}
}

void CompareInventory(FModMultiplayerReport& Report, EModMultiplayerRole Role, const FModMultiplayerManifest& Mounted,
                      const FLocalInventory* Local)
{
	if (Role != EModMultiplayerRole::Client && Role != EModMultiplayerRole::Server)
	{
		Report.Error = TEXT("Unknown Mod synchronization role.");
		return;
	}

	TMap<FGuid, FString> Versions;
	for (const auto& Entry : Mounted.Mods)
	{
		Versions.Add(Entry.Guid, Entry.Version);
	}

	Report.bReady = !Report.bRestartRequired;
	TSet<FGuid> Declared;
	for (const auto& Entry : Report.Manifest.Mods)
	{
		Declared.Add(Entry.Guid);
		if (!AppliesTo(Entry.Requirement, Role))
		{
			continue;
		}
		const FString Loaded = Versions.FindRef(Entry.Guid);
		const FString Version = Local && Entry.Version.IsEmpty() ? Local->Pins.FindRef(Entry.Guid) : Entry.Version;
		if (MatchesVersion(Loaded, Version))
		{
			continue;
		}

		auto& Difference = Report.Differences.AddDefaulted_GetRef();
		Difference.Mod = Entry;
		Difference.LoadedVersion = Loaded;
		Difference.bBlocking = Entry.Requirement != EModMultiplayerRequirement::Optional;
		Difference.Issue = Loaded.IsEmpty() ? EModMultiplayerIssue::Missing : EModMultiplayerIssue::VersionMismatch;
		if (Local)
		{
			DescribeLocalDifference(*Local, Version, Report.bRestartRequired, Difference);
		}
		if (Difference.bBlocking)
		{
			Report.bReady = false;
		}
	}

	for (const auto& Entry : Mounted.Mods)
	{
		if (!Declared.Contains(Entry.Guid))
		{
			auto& Extra = Report.Differences.AddDefaulted_GetRef();
			Extra.Mod = Entry;
			Extra.LoadedVersion = Entry.Version;
			Extra.Issue = EModMultiplayerIssue::Extra;
		}
	}
}

void AppendMissingLegacy(const Extension::FModSaveSnapshot& Snapshot, FModMultiplayerReport& Report)
{
	TSet<FString> Mounted;
	for (const auto& Package : Loader::IModLoaderModule::Get().GetMountedPackages())
	{
		if (!Package.Guid.IsValid())
		{
			Mounted.Add(Package.ModId);
		}
	}

	// Even a GUID-shaped v5 key is a legacy identity. Never route it to a catalog.
	for (const auto& Record : Snapshot.Mods)
	{
		if (Record.Guid.IsValid() || Mounted.Contains(Record.ModId))
		{
			continue;
		}
		auto& Difference = Report.Differences.AddDefaulted_GetRef();
		Difference.Mod.DisplayName = Record.ModId;
		Difference.Issue = EModMultiplayerIssue::LegacyMissing;
		Difference.bBlocking = Record.bRequired || Snapshot.References.ContainsByPredicate(
		                                             [&Record](const auto& Ref) { return Ref.ModId == Record.ModId; });
		if (Difference.bBlocking)
		{
			Report.bReady = false;
		}
		else
		{
			Difference.Mod.Requirement = EModMultiplayerRequirement::Optional;
		}
	}
}
} // namespace Mod::Management::Multiplayer

FModMultiplayerManifest UModMultiplayerSubsystem::GetMountedManifest(
    const TMap<FGuid, EModMultiplayerRequirement>& Requirements) const
{
	FModMultiplayerManifest Manifest;
	for (const auto& Package : Mod::Loader::IModLoaderModule::Get().GetMountedPackages())
	{
		if (!Package.Guid.IsValid())
		{
			continue;
		}
		auto& Entry = Manifest.Mods.AddDefaulted_GetRef();
		Entry.Guid = Package.Guid;
		Entry.Version = Package.Version;
		Entry.DisplayName = Package.DisplayName;
		if (const auto* Requirement = Requirements.Find(Package.Guid))
		{
			Entry.Requirement = *Requirement;
		}
	}
	return Manifest;
}

FModMultiplayerReport UModMultiplayerSubsystem::ComparePeer(const FModMultiplayerManifest& Expected,
                                                           const FModMultiplayerManifest& Peer,
                                                           EModMultiplayerRole Role) const
{
	FModMultiplayerReport Report;
	if (!Mod::Distribution::GetSettings().bEnableMultiplayerSync)
	{
		Report.Error = TEXT("Multiplayer Mod synchronization is disabled.");
		return Report;
	}
	if (!ValidateManifest(Expected, Report.Error) || !ValidateManifest(Peer, Report.Error))
	{
		return Report;
	}
	if (Peer.Mods.ContainsByPredicate([](const auto& Entry) { return Entry.Version.IsEmpty(); }))
	{
		Report.Error = TEXT("A peer inventory must report exact mounted versions.");
		return Report;
	}

	Report.Manifest = Expected;
	Mod::Management::Multiplayer::CompareInventory(Report, Role, Peer, nullptr);
	return Report;
}

FModMultiplayerReport UModMultiplayerSubsystem::InspectLocal(const FModMultiplayerManifest& Manifest,
                                                            EModMultiplayerRole Role) const
{
	using namespace Mod::Management;
	FModMultiplayerReport Report;
	if (!ValidateManifest(Manifest, Report.Error))
	{
		return Report;
	}

	Multiplayer::FLocalInventory Local;
	for (const FModInstallation& Item : GetInstallations())
	{
		if (Item.Guid.IsValid())
		{
			Local.Installed.FindOrAdd(Item.Guid).AddUnique(Item.Version);
		}
	}
	for (const FModInstallation& Item : GetSelectedInstallations())
	{
		Local.Selected.Add(Item.Guid, Item.Version);
	}
	Local.Pins = GetPinnedVersions();
	Report.Manifest = Manifest;
	Report.Providers = Multiplayer::ResolveProviders(Manifest);
	Report.bRestartRequired = GetGameInstance()->GetSubsystem<UModManagementSubsystem>()->IsRestartRequired();
	Multiplayer::CompareInventory(Report, Role, GetMountedManifest({}), &Local);
	return Report;
}

FModMultiplayerReport UModMultiplayerSubsystem::Preflight(const FModMultiplayerManifest& Manifest,
                                                         EModMultiplayerRole Role) const
{
	if (!Mod::Distribution::GetSettings().bEnableMultiplayerSync)
	{
		FModMultiplayerReport Report;
		Report.Error = TEXT("Multiplayer Mod synchronization is disabled.");
		return Report;
	}
	return InspectLocal(Manifest, Role);
}

FModMultiplayerReport UModMultiplayerSubsystem::PreflightSave(const FString& Source) const
{
	Mod::Extension::FModSaveSnapshot Snapshot;
	FModMultiplayerReport Report;
	if (!Mod::Extension::FModExtensionSave::ReadFile(Source, Snapshot, Report.Error))
	{
		return Report;
	}
	return PreflightSnapshot(Snapshot);
}

FModMultiplayerReport UModMultiplayerSubsystem::PreflightSnapshot(const Mod::Extension::FModSaveSnapshot& Snapshot) const
{
	using namespace Mod::Extension;
	FModMultiplayerReport Report;
	TArray<FModSaveMissingMod> Records;
	// An empty baseline yields every GUID with the save reader's reference-aware required flag.
	// Availability here also depends on the version, selection and actual mount.
	if (!FModExtensionSave::GetMissingMods(Snapshot, {}, Records, Report.Error))
	{
		return Report;
	}

	FModMultiplayerManifest Manifest;
	for (const auto& Record : Records)
	{
		auto& Entry = Manifest.Mods.AddDefaulted_GetRef();
		Entry.Guid = Record.Guid;
		Entry.Version = Record.Version;
		Entry.DisplayName = Record.DisplayName;
		Entry.Requirement = Record.bRequired ? EModMultiplayerRequirement::Required : EModMultiplayerRequirement::Optional;
	}
	Report = InspectLocal(Manifest, EModMultiplayerRole::Client);
	if (Report.Error.IsEmpty())
	{
		Mod::Management::Multiplayer::AppendMissingLegacy(Snapshot, Report);
	}
	return Report;
}
