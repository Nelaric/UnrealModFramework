// Copyright (c) 2026 Nelaric Contributors
/** @file ModSdkDistribution.cpp
 * @brief Resolves SDK releases, project references and exact development
 * dependency versions.
 */
#include "ModSdkDistribution.h"

#include "HAL/FileManager.h"
#include "Misc/EngineVersion.h"
#include "PublishingFiles.h"
#include "SdkInstall.h"

namespace Mod::Publishing::Sdk
{
namespace
{
bool SamePins(const TArray<FModSdkDependency>& A, const TArray<FModSdkDependency>& B)
{
	return A.Num() == B.Num() &&
	       !A.ContainsByPredicate(
	           [&B](const FModSdkDependency& Pin)
	           {
		           return !B.ContainsByPredicate(
		               [&Pin](const FModSdkDependency& Other)
		               { return Other.PluginName == Pin.PluginName && Other.Version == Pin.Version; });
	           });
}

/** @brief Expand each exact dependency once. Conflicting versions cannot
 * coexist in a project's Plugins directory.
 */
bool ResolveDependencies(const FString& Catalog, FModSdkRelease& Release, TArray<FBundle>& Bundles, FString& Error)
{
	TMap<FString, FString> Versions;
	Versions.Add(Release.PluginName.ToLower(), Release.Version);
	TArray<FModSdkDependency> Pending = MoveTemp(Release.DevelopmentDependencies);
	Pending.Append(Release.ProjectDependencies);
	for (int32 Index = 0; Index < Pending.Num(); ++Index)
	{
		const FModSdkDependency Pin = Pending[Index];
		const FString Key = Pin.PluginName.ToLower();
		if (const FString* Existing = Versions.Find(Key))
		{
			if (*Existing != Pin.Version)
			{
				Error = TEXT("Conflicting SDK dependency versions for ") + Pin.PluginName;
				return false;
			}
			continue;
		}
		FBundle& Dependency = Bundles.AddDefaulted_GetRef();
		if (!ReadRelease(Catalog, Pin, Dependency, Error))
		{
			return false;
		}
		if (!IsCompatible(Dependency.Release, Release.GameId, Release.GameVersion))
		{
			Error = TEXT("Incompatible SDK development dependency: ") + Pin.PluginName;
			return false;
		}
		Versions.Add(Key, Pin.Version);
		Release.DevelopmentDependencies.Add(Pin);
		Pending.Append(Dependency.Release.DevelopmentDependencies);
	}
	return true;
}

bool PublishSdk(const FModSdkRequest& Request, const FString& Catalog, FModSdkReport& Report)
{
	if (Request.BundleDirectory.IsEmpty())
	{
		Report.Error = TEXT("Select the copy-ready SDK bundle to publish.");
		return false;
	}
	FBundle Bundle;
	const FString Root = Files::EditorPath(Request.BundleDirectory);
	if (!ReadBundle(Root, Bundle, Report.Error))
	{
		return false;
	}
	Bundle.Release.DevelopmentDependencies = Request.DevelopmentDependencies;
	Report.Release = Bundle.Release;
	Report.bCompatible = IsCompatible(Report.Release, {}, Request.GameVersion);
	if (!Report.bCompatible || (!Request.PluginName.IsEmpty() && Request.PluginName != Report.Release.PluginName) ||
	    (!Request.Version.IsEmpty() && Request.Version != Report.Release.Version))
	{
		Report.Error = TEXT("The selected SDK does not match the requested release or this UE Editor build.");
		return false;
	}
	// Dependencies must have been published separately. Only the explicitly supplied bundle is copied.
	TArray<FBundle> Dependencies;
	if (!ResolveDependencies(Catalog, Report.Release, Dependencies, Report.Error))
	{
		return false;
	}
	Report.Directory = PluginCatalog(Catalog, Report.Release.PluginName) / Report.Release.Version;
	return PublishBundle(Bundle, Report.Directory, Report.Error);
}

bool IsReferenced(const FJsonObject& Project, const FBundle& Bundle)
{
	const TArray<TSharedPtr<FJsonValue>>* Plugins = nullptr;
	if (Project.TryGetArrayField(TEXT("Plugins"), Plugins))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Plugins)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			FString Name;
			bool bEnabled = false;
			if (Value->TryGetObject(Entry) && (*Entry)->TryGetStringField(TEXT("Name"), Name) &&
			    Name.Equals(Bundle.Release.PluginName, ESearchCase::IgnoreCase))
			{
				return (*Entry)->TryGetBoolField(TEXT("Enabled"), bEnabled) && bEnabled;
			}
		}
	}
	return Bundle.bEnabledByDefault;
}

bool MatchesProjectEngine(const FJsonObject& Project)
{
	FString Association;
	if (!Project.TryGetStringField(TEXT("EngineAssociation"), Association) || Association.IsEmpty() ||
	    !FChar::IsDigit(Association[0]))
	{
		// Custom engine associations are opaque. The actual build ID is checked on every SDK.
		return true;
	}
	const FEngineVersion& Engine = FEngineVersion::Current();
	return Association == Engine.ToString(EVersionComponent::Minor) ||
	       Association == Engine.ToString(EVersionComponent::Patch);
}

FString DetectPlugin(const FString& Plugins)
{
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *(Plugins / TEXT("*")), false, true);
	FString Match;
	for (const FString& Name : Names)
	{
		FString Error;
		FBundle Installed;
		if (FPaths::FileExists(Plugins / Name / TEXT("Manifest.json")) &&
		    ReadBundle(Plugins / Name, Installed, Error) && Installed.Release.PluginName == Name)
		{
			if (!Match.IsEmpty())
			{
				return {};
			}
			Match = Name;
		}
	}
	return Match;
}

FString LatestRelease(const FString& Catalog, const FString& Plugin, const FString& GameId, const FString& GameVersion)
{
	TArray<FString> Versions;
	IFileManager::Get().FindFiles(Versions, *(PluginCatalog(Catalog, Plugin) / TEXT("*")), false, true);
	FString Latest;
	for (const FString& Version : Versions)
	{
		if (!IsVersion(Version) || (!Latest.IsEmpty() && !IsNewer(Version, Latest)))
		{
			continue;
		}
		FModSdkDependency Pin;
		Pin.PluginName = Plugin;
		Pin.Version = Version;
		FBundle Bundle;
		FString Error;
		if (ReadRelease(Catalog, Pin, Bundle, Error) && IsCompatible(Bundle.Release, GameId, GameVersion))
		{
			Latest = Version;
		}
	}
	return Latest;
}

bool IsComplete(const FBundle& Bundle)
{
	return !Bundle.Inventory.ContainsByPredicate([&Bundle](const FString& File)
	                                             { return !FPaths::FileExists(Bundle.Root / File); });
}

/** @brief One operation on a standalone project, with no dependency on the
 * running project's loaded plugins.
 */
class FAuthorProject
{
public:
	FAuthorProject(const FModSdkRequest& InRequest, const FString& InCatalog, FModSdkReport& InReport)
	    : Request(InRequest), Catalog(InCatalog), Report(InReport)
	{
	}

	bool Run(EModSdkAction Action)
	{
		if (!ReadProject())
		{
			return false;
		}
		if (!Catalog.IsEmpty())
		{
			Report.AvailableVersion = LatestRelease(Catalog, Plugin, GameId, GameVersion);
			UpdateStatus();
		}
		if (Action == EModSdkAction::Check)
		{
			return CheckInstallation();
		}
		return SelectAndInstall(Action);
	}

private:
	bool ReadProject()
	{
		FString ProjectFile;
		if (!Files::ResolveProject(Request.ProjectFile, ProjectFile, Report.Error) ||
		    !Files::ReadObject(ProjectFile, Project, Report.Error))
		{
			return false;
		}
		if (!MatchesProjectEngine(*Project))
		{
			Report.Error = TEXT("Open the publishing host with the UE version selected by the author project.");
			return false;
		}
		Root = FPaths::GetPath(ProjectFile);
		LockPath = Root / TEXT("Config/ModSDK.lock.json");
		if (FPaths::FileExists(LockPath))
		{
			if (!Files::Read(LockPath, Lock, Report.Error))
			{
				return false;
			}
			if (!IsPluginName(Lock.PluginName) || !IsVersion(Lock.Version) || Lock.GameId.IsEmpty() ||
			    Lock.GameVersion.IsEmpty() || (!Request.PluginName.IsEmpty() && Request.PluginName != Lock.PluginName))
			{
				Report.Error = TEXT("The SDK lock is invalid or belongs to another plugin: ") + LockPath;
				return false;
			}
			Report.LockedVersion = Lock.Version;
		}
		Plugin = Lock.PluginName.IsEmpty() ? Request.PluginName : Lock.PluginName;
		if (Plugin.IsEmpty())
		{
			Plugin = DetectPlugin(Root / TEXT("Plugins"));
		}
		if (!IsPluginName(Plugin))
		{
			Report.Error = TEXT("Specify one SDK plugin by name or supply a project with a valid SDK lock.");
			return false;
		}
		Report.Directory = Root / TEXT("Plugins") / Plugin;
		if (FPaths::DirectoryExists(Report.Directory))
		{
			if (!ReadBundle(Report.Directory, Installed, Report.Error))
			{
				return false;
			}
			if (Installed.Release.PluginName != Plugin)
			{
				Report.Error = TEXT("Installed SDK name does not match its directory.");
				return false;
			}
			Report.InstalledVersion = Installed.Release.Version;
			Report.bReferenced = IsReferenced(*Project, Installed);
		}
		const FModSdkRelease& Baseline = Lock.Version.IsEmpty() ? Installed.Release : Lock;
		GameId = Baseline.GameId;
		GameVersion = Request.GameVersion.IsEmpty() ? Baseline.GameVersion : Request.GameVersion;
		return true;
	}

	void UpdateStatus()
	{
		const FString& Baseline = Report.InstalledVersion.IsEmpty() ? Report.LockedVersion : Report.InstalledVersion;
		Report.bUpdateAvailable =
		    !Baseline.IsEmpty() && !Report.AvailableVersion.IsEmpty() && IsNewer(Report.AvailableVersion, Baseline);
	}

	bool CheckInstallation()
	{
		if (Report.InstalledVersion.IsEmpty())
		{
			Report.Error = TEXT("No installed authoring SDK at ") + Report.Directory;
			return false;
		}
		Report.Release = Installed.Release;
		Report.bCompatible = IsCompatible(Installed.Release, GameId, GameVersion);
		if (!Report.bCompatible || !Report.bReferenced || !IsComplete(Installed))
		{
			Report.Error = TEXT("The installed SDK is disabled, incomplete or incompatible with the game or UE build.");
			return false;
		}
		if ((!Request.Version.IsEmpty() && Request.Version != Report.InstalledVersion) ||
		    (!Lock.Version.IsEmpty() && (Report.InstalledVersion != Lock.Version ||
		                                 !IsCompatible(Lock, Installed.Release.GameId, Installed.Release.GameVersion))))
		{
			Report.Error = TEXT("The installed SDK does not match the requested or locked release.");
			return false;
		}
		if (!Lock.Version.IsEmpty())
		{
			Report.Release = Lock;
		}
		TArray<FModSdkDependency> Pins = Report.Release.DevelopmentDependencies;
		Pins.Append(Request.DevelopmentDependencies);
		for (const FModSdkDependency& Pin : Pins)
		{
			FBundle Dependency;
			FString Error;
			if (!IsPluginName(Pin.PluginName) || !IsVersion(Pin.Version) ||
			    !ReadBundle(Root / TEXT("Plugins") / Pin.PluginName, Dependency, Error) ||
			    Dependency.Release.PluginName != Pin.PluginName || Dependency.Release.Version != Pin.Version ||
			    !IsCompatible(Dependency.Release, Installed.Release.GameId, Installed.Release.GameVersion) ||
			    !IsReferenced(*Project, Dependency) || !IsComplete(Dependency))
			{
				Report.MissingDependencies.Add(Pin);
			}
		}
		if (!Report.MissingDependencies.IsEmpty())
		{
			Report.Error = TEXT("Required SDK development dependencies are missing, disabled or incompatible.");
			return false;
		}
		return true;
	}

	bool SelectAndInstall(EModSdkAction Action)
	{
		const bool bPinned = Action == EModSdkAction::Download && !Lock.Version.IsEmpty();
		if (bPinned && ((!Request.Version.IsEmpty() && Request.Version != Lock.Version) ||
		                !IsCompatible(Lock, GameId, GameVersion) ||
		                (!Request.DevelopmentDependencies.IsEmpty() &&
		                 !SamePins(Request.DevelopmentDependencies, Lock.ProjectDependencies))))
		{
			Report.Error = TEXT("Download respects the project lock. Use Update or Lock to change the release.");
			return false;
		}
		FModSdkDependency Pin;
		Pin.PluginName = Plugin;
		Pin.Version = bPinned ? Lock.Version : Request.Version;
		if (Pin.Version.IsEmpty())
		{
			Pin.Version = Report.AvailableVersion;
			if (Pin.Version.IsEmpty())
			{
				Report.Error = TEXT("No compatible SDK release found for this game and UE Editor build.");
				return false;
			}
			if (!Report.InstalledVersion.IsEmpty() && IsNewer(Report.InstalledVersion, Pin.Version))
			{
				Report.Error = TEXT("The catalog only has older SDKs. Select an exact version to downgrade.");
				return false;
			}
		}
		TArray<FBundle> Bundles;
		if (!ReadRelease(Catalog, Pin, Bundles.AddDefaulted_GetRef(), Report.Error))
		{
			return false;
		}
		Report.Release = Bundles[0].Release;
		Report.bCompatible = IsCompatible(Report.Release, GameId, GameVersion);
		if (!Report.bCompatible)
		{
			Report.Error = TEXT("The selected SDK does not match the game or this UE Editor build.");
			return false;
		}
		Report.Release.ProjectDependencies =
		    Request.DevelopmentDependencies.IsEmpty() ? Lock.ProjectDependencies : Request.DevelopmentDependencies;
		if (!ResolveDependencies(Catalog, Report.Release, Bundles, Report.Error))
		{
			return false;
		}
		if (bPinned && !SamePins(Lock.DevelopmentDependencies, Report.Release.DevelopmentDependencies))
		{
			Report.Error = TEXT("The catalog dependencies differ from the project lock.");
			return false;
		}
		if (Action == EModSdkAction::Lock)
		{
			if (!Files::Write(LockPath, Report.Release, Report.Error))
			{
				return false;
			}
		}
		else
		{
			for (const FBundle& Bundle : Bundles)
			{
				if (!IsReferenced(*Project, Bundle))
				{
					Report.Error = TEXT("The author project does not enable ") + Bundle.Release.PluginName;
					return false;
				}
			}
			if (!Install(Root, LockPath, Bundles, Report))
			{
				return false;
			}
			Report.InstalledVersion = Report.Release.Version;
			Report.bReferenced = true;
		}
		Report.LockedVersion = Report.Release.Version;
		UpdateStatus();
		return true;
	}

	const FModSdkRequest& Request;
	const FString& Catalog;
	FModSdkReport& Report;
	TSharedPtr<FJsonObject> Project;
	FModSdkRelease Lock;
	FBundle Installed;
	FString Root;
	FString LockPath;
	FString Plugin;
	FString GameId;
	FString GameVersion;
};
} // namespace
} // namespace Mod::Publishing::Sdk

FModSdkReport UModSdkDistributionLibrary::DistributeGameSDK(EModSdkAction Action, const FModSdkRequest& Request)
{
	using namespace Mod::Publishing::Sdk;
	FModSdkReport Report;
	FString Catalog;
	if (!Request.CatalogDirectory.IsEmpty())
	{
		Catalog = Mod::Publishing::Files::EditorPath(Request.CatalogDirectory);
	}
	else if (Action != EModSdkAction::Check)
	{
		Report.Error = TEXT("A trusted SDK catalog directory is required.");
		return Report;
	}
	switch (Action)
	{
	case EModSdkAction::Publish:
		Report.bSuccess = PublishSdk(Request, Catalog, Report);
		break;
	case EModSdkAction::Download:
	case EModSdkAction::Check:
	case EModSdkAction::Update:
	case EModSdkAction::Lock:
		Report.bSuccess = FAuthorProject(Request, Catalog, Report).Run(Action);
		break;
	default:
		Report.Error = TEXT("Unknown SDK action.");
		break;
	}
	return Report;
}
