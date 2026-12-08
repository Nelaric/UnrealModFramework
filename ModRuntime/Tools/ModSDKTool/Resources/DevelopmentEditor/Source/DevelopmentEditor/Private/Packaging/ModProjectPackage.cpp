// Copyright (c) 2026 Nelaric Contributors
#include "ModProjectPackage.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Paths.h"
#include "ModPackageBuilder.h"
#include "Modules/ModuleManager.h"
#include "PackageMigrationContext.h"
#include "PluginDescriptor.h"

DEFINE_LOG_CATEGORY_STATIC(LogModProjectPackaging, Log, All);

namespace Mod::Editor
{
namespace
{
bool MigrateProjectContent(const FString& Destination, bool bNativeOnlyAllowed, TMap<FName, FString>& OutPackages)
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
	if (Packages.IsEmpty())
	{
		if (bNativeOnlyAllowed)
		{
			return true;
		}
		UE_LOG(LogModProjectPackaging, Error, TEXT("The author project contains no assets or maps to cook."));
		return false;
	}
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	const FDelegateHandle Handle = Tools.GetOnPackageMigration().AddLambda(
	    [&OutPackages](UE::AssetTools::FPackageMigrationContext& Context)
	    {
		    using EStep = UE::AssetTools::FPackageMigrationContext::EPackageMigrationStep;
		    if (Context.GetCurrentStep() == EStep::InstancedPackagesSaved)
		    {
			    for (const auto& Package : Context.GetMigrationPackagesData())
			    {
				    if (FPaths::FileExists(Package.GetDestinationFilename()))
				    {
					    OutPackages.Add(FName(*Package.GetOriginalPackageName()), Package.GetInstancedPackageName());
				    }
			    }
		    }
	    });
	TArray<FName> Names = Packages.Array();
	Names.Sort(FNameLexicalLess());
	Tools.MigratePackages(Names, Destination, FMigrationOptions());
	Tools.GetOnPackageMigration().Remove(Handle);
	for (FName Package : Names)
	{
		if (!OutPackages.Contains(Package))
		{
			UE_LOG(LogModProjectPackaging, Error, TEXT("Could not migrate project package '%s'."), *Package.ToString());
			return false;
		}
	}
	return true;
}

} // namespace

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

bool StageProjectContent(const FModPackageRequest& Request, const FString& WorkDirectory, FProjectModStage& OutStage,
                         bool bNativeOnlyAllowed)
{
	const FString Directory = WorkDirectory / TEXT("Plugins") / Request.ProjectName;
	OutStage.ContentDirectory = Directory / TEXT("Content");
	FPluginDescriptor Plugin;
	Plugin.bCanContainContent = true;
	FText Error;
	return !FPaths::DirectoryExists(Directory) && IFileManager::Get().MakeDirectory(*OutStage.ContentDirectory, true) &&
	       Plugin.Save(Directory / (Request.ProjectName + TEXT(".uplugin")), Error) &&
	       MigrateProjectContent(OutStage.ContentDirectory, bNativeOnlyAllowed, OutStage.MigratedPackages);
}
} // namespace Mod::Editor
