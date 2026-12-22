// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectPackage.cpp
 * @brief Resolve project identity and migrate assets under the Mod GUID.
 */
#include "ModProjectPackage.h"

#if UMF_WITH_PORTABLE_CONTENT
#include "Algo/TopologicalSort.h"
#include "ModContentCompiler/Animation/ModAnimationLoad.h"
#endif

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/Level.h"
#include "Engine/World.h"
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
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/SoftObjectPath.h"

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
// External actors and objects travel with a selected world. Their own runtime references
// must enter the walk even when the map does not serialize an explicit package edge.
void AppendWorldPackages(IAssetRegistry& Registry, FName World, TArray<FName>& Dependencies)
{
	for (const FString& Path : ULevel::GetExternalObjectsPaths(World.ToString()))
	{
		if (!Path.StartsWith(TEXT("/Game/")))
		{
			continue;
		}
		Registry.ScanPathsSynchronous({Path}, /*bForceRescan=*/true, /*bIgnoreDenyListScanFilters=*/true);
		TArray<FAssetData> External;
		Registry.GetAssetsByPath(FName(*Path), External, true, true);
		for (const FAssetData& Asset : External)
		{
			const FName Outer = Asset.GetOptionalOuterPathName();
			if (!Outer.IsNone() && FSoftObjectPath(Outer.ToString()).GetLongPackageFName() == World)
			{
				Dependencies.Add(Asset.PackageName);
			}
		}
	}
}

bool CollectProjectPackages(TSet<FName> Packages, FProjectModStage* Portable, TArray<FName>& OutPackages,
                            FString& OutError)
{
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	TArray<FName> Pending = Packages.Array();
#if UMF_WITH_PORTABLE_CONTENT
	TSet<FName> Sequences;
#endif
	while (!Pending.IsEmpty())
	{
		const FName Name = Pending.Pop(EAllowShrinking::No);
		TArray<FName> Dependencies;
		// Game selects both hard and soft runtime edges, excluding editor-only references.
		if (!Registry.GetAssetPackageDataCopy(Name).IsSet() ||
		    !Registry.GetDependencies(Name, Dependencies, UE::AssetRegistry::EDependencyCategory::Package,
		                              UE::AssetRegistry::EDependencyQuery::Game))
		{
			OutError = TEXT("Cannot read reachable project package: ") + Name.ToString();
			return false;
		}
		TArray<FAssetData> Assets;
		Registry.GetAssetsByPackageName(Name, Assets, /*bIncludeOnlyOnDiskAssets=*/true,
		                                /*bSkipARFilteredAssets=*/false);
		for (const FAssetData& Asset : Assets)
		{
			if (Asset.AssetClassPath == UWorld::StaticClass()->GetClassPathName())
			{
				AppendWorldPackages(Registry, Name, Dependencies);
			}
#if UMF_WITH_PORTABLE_CONTENT
			if (Portable && Asset.AssetClassPath == FTopLevelAssetPath(TEXT("/Script/Engine"), TEXT("AnimSequence")))
			{
				Sequences.Add(Name);
			}
#endif
		}
		for (FName Dependency : Dependencies)
		{
			if (!Packages.Contains(Dependency) && Dependency.ToString().StartsWith(TEXT("/Game/")))
			{
				Packages.Add(Dependency);
				Pending.Add(Dependency);
			}
		}
	}
#if UMF_WITH_PORTABLE_CONTENT
	if (Portable && !Sequences.IsEmpty())
	{
		// Loading a clip may eagerly load its reference pose. Give each
		// sequence its own valid preview clock before loading its users.
		Portable->AnimationSources = Sequences.Array();
		Portable->AnimationSources.Sort(FNameLexicalLess());
		auto Dependencies = [&](FName Name)
		{
			TArray<FName> Result;
			Registry.GetDependencies(Name, Result, UE::AssetRegistry::EDependencyCategory::Package,
			                         UE::AssetRegistry::EDependencyQuery::Hard);
			Result.RemoveAll([&](FName Item) { return !Sequences.Contains(Item); });
			return Result;
		};
		Algo::TopologicalSort(Portable->AnimationSources, Dependencies, Algo::ETopologicalSort::AllowCycles);
	}
#endif
	OutPackages = Packages.Array();
	OutPackages.Sort(FNameLexicalLess());
	return true;
}

void MakeImportPathsPortable(UPackage& Snapshot)
{
	// Work only on the temporary instance. Calling SetSourceFiles here would reopen the author's files
	// and recompute provenance. Keep the stored hashes, timestamps and labels unchanged.
	const auto Normalize = [&Snapshot](UObject* Object)
	{
		auto* Import = Cast<UAssetImportData>(Object);
		if (!Import || Import->GetPackage() != &Snapshot)
		{
			return true;
		}
		for (auto& File : Import->SourceData.SourceFiles)
		{
			FString& Path = File.RelativeFilename;
			Path.ReplaceCharInline(TEXT('\\'), TEXT('/'));
			if (Path.StartsWith(TEXT("/")) || Path.Contains(TEXT(":")) || Path.StartsWith(TEXT("../")) ||
			    Path.Contains(TEXT("/../")))
			{
				Path.ReplaceCharInline(TEXT(':'), TEXT('/'));
				Path = FPaths::GetCleanFilename(Path);
			}
		}
		return true;
	};
	ForEachObjectWithPackage(&Snapshot, Normalize);
}

bool MigrateProjectContent(const TArray<FName>& Names, const FString& Destination, bool bPortable,
                           FProjectModStage& Stage, FString& OutError)
{
	const FString Root = TEXT("/") + Stage.PluginName + TEXT("/");
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	FString FailedPackage;
#if UMF_WITH_PORTABLE_CONTENT
	FAnimationSourceLoad Animations;
	FString AnimationError;
#endif
	const FDelegateHandle Handle = Tools.GetOnPackageMigration().AddLambda(
	    [&, bPortable](UE::AssetTools::FPackageMigrationContext& Context)
	    {
		    using EStep = UE::AssetTools::FPackageMigrationContext::EPackageMigrationStep;
		    if (bPortable && !Context.GetDestinationMountPoint().GetRootPath().Equals(Root, ESearchCase::CaseSensitive))
		    {
			    return;
		    }
#if UMF_WITH_PORTABLE_CONTENT
		    if (bPortable)
		    {
			    Animations.OnMigration(Context, Stage, AnimationError);
		    }
#endif
		    if (bPortable && Context.GetCurrentStep() == EStep::InstancedPackagesLoaded)
		    {
			    for (const auto& Package : Context.GetMigrationPackagesData())
			    {
				    UPackage* Snapshot = Package.GetInstancedPackage();
				    if (Package.bNeedToBeSaveMigrated && IsValid(Snapshot) &&
				        Snapshot->GetName().StartsWith(Root, ESearchCase::CaseSensitive))
				    {
					    MakeImportPathsPortable(*Snapshot);
				    }
			    }
		    }
		    if (Context.GetCurrentStep() != EStep::InstancedPackagesSaved)
		    {
			    return;
		    }
		    // AssetTools saves rehydrated source packages. Check dependencies as well as requested roots.
		    for (const auto& Package : Context.GetMigrationPackagesData())
		    {
			    const bool bInRoot = Package.GetInstancedPackageName().StartsWith(Root, ESearchCase::CaseSensitive);
			    if (bPortable)
			    {
				    if (!Package.bNeedToBeSaveMigrated || !bInRoot ||
				        IFileManager::Get().FileSize(*Package.GetDestinationFilename()) <= 0)
				    {
					    FailedPackage = Package.GetOriginalPackageName();
					    return;
				    }
			    }
			    else if (!bInRoot || !FPaths::FileExists(Package.GetDestinationFilename()))
			    {
				    continue;
			    }
			    Stage.MigratedPackages.Add(FName(*Package.GetOriginalPackageName()), Package.GetInstancedPackageName());
		    }
	    });
	// The dependency walk above already selected the runtime closure. AssetTools would
	// otherwise expand it again with editor-only and project plugin dependencies.
	FMigrationOptions Options;
	Options.bIgnoreDependencies = true;
	Tools.MigratePackages(Names, Destination, Options);
	Tools.GetOnPackageMigration().Remove(Handle);
#if UMF_WITH_PORTABLE_CONTENT
	if (!AnimationError.IsEmpty())
	{
		OutError = MoveTemp(AnimationError);
		return false;
	}
#endif
	if (!FailedPackage.IsEmpty())
	{
		OutError = TEXT("Failed to stage a complete source package for ") + FailedPackage;
		return false;
	}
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

bool FProjectModStage::ResolveSourcePath(FString& Path) const
{
	const FString Root = TEXT("/") + PluginName + TEXT("/");
	const FString Source =
	    Path.StartsWith(Root, ESearchCase::CaseSensitive) ? TEXT("/Game/") + Path.RightChop(Root.Len()) : Path;
	if (!Source.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || Source.Contains(TEXT(":")) ||
	    !FPackageName::IsValidObjectPath(Source))
	{
		return false;
	}
	Path = Source;
	return true;
}

bool FProjectModStage::RemapObjectPath(FString& Path) const
{
	const FString Package = FPackageName::ObjectPathToPackageName(Path);
	const FString* Migrated = MigratedPackages.Find(FName(*Package));
	if (!Migrated || Migrated->Len() + Path.Len() - Package.Len() > 512)
	{
		return false;
	}
	Path = *Migrated + Path.Mid(Package.Len());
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

bool StageProjectContent(const FString& WorkDirectory, TSet<FName> Roots, bool bHasPrograms, bool bPortable,
                         FProjectModStage& OutStage, FString& OutError)
{
	if (Roots.IsEmpty())
	{
		if (!bHasPrograms)
		{
			OutError = TEXT("No Mod programs, Blueprint implementations or extension assets to package.");
		}
		return bHasPrograms;
	}
	TArray<FName> Packages;
	if (!CollectProjectPackages(MoveTemp(Roots), bPortable ? &OutStage : nullptr, Packages, OutError))
	{
		return false;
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
	return MigrateProjectContent(Packages, Content, bPortable, OutStage, OutError);
}
} // namespace Mod::Editor
