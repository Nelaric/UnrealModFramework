// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectPackage.cpp
 * @brief Resolves the author identity, migrates assets and runs child
 * packaging
 * processes.
 */
#include "ModProjectPackage.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PackageMigrationContext.h"
#include "PluginDescriptor.h"

DEFINE_LOG_CATEGORY_STATIC(LogModProjectPackaging, Log, All);

namespace Mod::Editor
{
bool ResolveProjectGuid(FGuid& OutGuid, FString& OutError)
{
	// Only this short read-modify-write step is serialized across commandlets. Never read a
	// platform override or a cached Game.ini from the editor that launched this build.
	FSystemWideCriticalSection Lock(TEXT("UMFProjectGuid"), FTimespan::FromSeconds(10));
	if (!Lock.IsValid())
	{
		OutError = TEXT("Could not acquire the Mod project GUID lock.");
		return false;
	}

	const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("DefaultGame.ini"));
	FConfigFile Config;
	if (FPaths::FileExists(Filename))
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Filename))
		{
			OutError = TEXT("Could not read ") + Filename;
			return false;
		}
		Config.ProcessInputFileContents(Text, Filename);
		TArray<FString> Values;
		if (Config.GetArray(TEXT("Mod"), TEXT("Guid"), Values))
		{
			if (Values.Num() != 1 || !ParseModGuid(Values[0], OutGuid))
			{
				OutError = TEXT("Expected one nonzero GUID for [Mod] Guid in ") + Filename;
				return false;
			}
			return true;
		}
	}

	OutGuid = FGuid::NewGuid();
	Config.SetString(TEXT("Mod"), TEXT("Guid"), *OutGuid.ToString(EGuidFormats::DigitsLower));
	// Updating just this key preserves unrelated project settings and array operators.
	if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true) ||
	    !Config.UpdateSinglePropertyInSection(*Filename, TEXT("Guid"), TEXT("Mod")))
	{
		OutError = TEXT("Could not persist [Mod] Guid in ") + Filename;
		return false;
	}
	return true;
}

namespace
{
TArray<FName> CollectProjectPackages()
{
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	Registry.ScanPathsSynchronous({TEXT("/Game")});
	Registry.WaitForCompletion();
	TArray<FAssetData> Assets;
	Registry.GetAssetsByPath(TEXT("/Game"), Assets, true, true);
	TSet<FName> Packages;
	for (const FAssetData& Asset : Assets)
	{
		const FString Name = Asset.PackageName.ToString();
		if (!Asset.IsRedirector() && !Name.StartsWith(TEXT("/Game/__ExternalActors__/")) &&
		    !Name.StartsWith(TEXT("/Game/__ExternalObjects__/")))
		{
			Packages.Add(Asset.PackageName);
		}
	}
	TArray<FName> Names = Packages.Array();
	Names.Sort(FNameLexicalLess());
	return Names;
}

bool MigrateProjectContent(const TArray<FName>& Names, const FString& Destination, FProjectModStage& Stage,
                           FString& OutError)
{
	const FString Root = TEXT("/") + Stage.PluginName + TEXT("/");
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	const FDelegateHandle Handle = Tools.GetOnPackageMigration().AddLambda(
	    [&Stage, &Root](UE::AssetTools::FPackageMigrationContext& Context)
	    {
		    using EStep = UE::AssetTools::FPackageMigrationContext::EPackageMigrationStep;
		    if (Context.GetCurrentStep() == EStep::InstancedPackagesSaved)
		    {
			    for (const auto& Package : Context.GetMigrationPackagesData())
			    {
				    if (Package.GetInstancedPackageName().StartsWith(Root, ESearchCase::CaseSensitive) &&
				        FPaths::FileExists(Package.GetDestinationFilename()))
				    {
					    Stage.MigratedPackages.Add(FName(*Package.GetOriginalPackageName()),
					                               Package.GetInstancedPackageName());
				    }
			    }
		    }
	    });
	Tools.MigratePackages(Names, Destination, FMigrationOptions());
	Tools.GetOnPackageMigration().Remove(Handle);
	for (FName Package : Names)
	{
		if (!Stage.MigratedPackages.Contains(Package))
		{
			OutError = TEXT("Could not migrate project package ") + Package.ToString();
			return false;
		}
	}
	return true;
}

} // namespace

bool ParseModGuid(const FString& Text, FGuid& OutGuid)
{
	return (FGuid::ParseExact(Text, EGuidFormats::Digits, OutGuid) ||
	        FGuid::ParseExact(Text, EGuidFormats::DigitsWithHyphens, OutGuid)) &&
	       OutGuid.IsValid();
}

bool FProjectModStage::RemapObjectPath(FString& Path) const
{
	// The temporary mount is released when migration completes. Validate the author path
	// against /Game and take the destination from the saved package map.
	const FString Root = TEXT("/") + PluginName + TEXT("/");
	const FString Source =
	    Path.StartsWith(Root, ESearchCase::CaseSensitive) ? TEXT("/Game/") + Path.RightChop(Root.Len()) : Path;
	if (!Source.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || Source.Contains(TEXT(":")) ||
	    !FPackageName::IsValidObjectPath(Source))
	{
		return false;
	}
	const FString Package = FPackageName::ObjectPathToPackageName(Source);
	const FString* Migrated = MigratedPackages.Find(FName(*Package));
	if (!Migrated || Migrated->Len() + Source.Len() - Package.Len() > 512)
	{
		return false;
	}
	Path = *Migrated + Source.Mid(Package.Len());
	return true;
}

bool RunPackagingProcess(const FString& Executable, const FString& Arguments, double Deadline,
                         const FString& WorkingDirectory)
{
	if (FPlatformTime::Seconds() >= Deadline)
	{
		return false;
	}
	TAtomic<int32> ExitCode{INDEX_NONE};
	FMonitoredProcess Process(Executable, Arguments, WorkingDirectory.IsEmpty() ? FPaths::RootDir() : WorkingDirectory,
	                          true);
	Process.OnOutput().BindLambda([](const FString& Line)
	                              { UE_LOG(LogModProjectPackaging, Display, TEXT("%s"), *Line); });
	Process.OnCompleted().BindLambda([&ExitCode](int32 Code) { ExitCode.Store(Code); });
	Process.OnCanceled().BindLambda([&ExitCode] { ExitCode.Store(1); });
	if (!Process.Launch())
	{
		return false;
	}
	bool bTimedOut = false;
	while (ExitCode.Load() == INDEX_NONE)
	{
		Process.Update();
		if (!bTimedOut && FPlatformTime::Seconds() > Deadline)
		{
			bTimedOut = true;
			Process.Cancel(true);
		}
		FPlatformProcess::Sleep(0.05f);
	}
	return !bTimedOut && ExitCode.Load() == 0;
}

bool HasModProjectContent()
{
	return !CollectProjectPackages().IsEmpty();
}

bool StageProjectContent(const FString& WorkDirectory, bool bHasPrograms, FProjectModStage& OutStage, FString& OutError)
{
	const TArray<FName> Packages = CollectProjectPackages();
	if (Packages.IsEmpty() && !bHasPrograms)
	{
		OutError = TEXT("The author project contains no assets, maps or SDK implementations to package.");
		return false;
	}
	if (!OutStage.Guid.IsValid() && !ResolveProjectGuid(OutStage.Guid, OutError))
	{
		return false;
	}
	OutStage.PluginName = TEXT("Mod_") + OutStage.Guid.ToString(EGuidFormats::DigitsLower);
	if (Packages.IsEmpty())
	{
		return true;
	}

	const FString Directory = WorkDirectory / TEXT("Plugins") / OutStage.PluginName;
	OutStage.ContentDirectory = Directory / TEXT("Content");
	const FString& Content = OutStage.ContentDirectory;
	if (IPluginManager::Get().FindPlugin(OutStage.PluginName) || FPaths::DirectoryExists(Directory) ||
	    !IFileManager::Get().MakeDirectory(*Content, true))
	{
		OutError = TEXT("Could not create an isolated Mod plugin at ") + Directory;
		return false;
	}
	FPluginDescriptor Plugin;
	Plugin.bCanContainContent = true;
	FText Error;
	if (!Plugin.Save(Directory / (OutStage.PluginName + TEXT(".uplugin")), Error))
	{
		OutError = Error.ToString();
		return false;
	}
	return MigrateProjectContent(Packages, Content, OutStage, OutError);
}
} // namespace Mod::Editor
