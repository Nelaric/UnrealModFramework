// Copyright (c) 2026 Nelaric Contributors
#include "ModProjectCook.h"

#include "DesktopPlatformModule.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ModArchiveWriter.h"
#include "ModPackageBuilder.h"
#include "ModPackageFormat.h"
#include "ModProjectPackage.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogModProjectCook, Log, All);

namespace Mod::Editor
{
namespace
{
bool SaveResponse(const FString& Path, const FString& Text)
{
	return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8);
}

void EnablePlugin(TArray<TSharedPtr<FJsonValue>>& Plugins, const FString& Name)
{
	Plugins.RemoveAll(
	    [&Name](const TSharedPtr<FJsonValue>& Value)
	    {
		    const TSharedPtr<FJsonObject>* Entry = nullptr;
		    FString Candidate;
		    return Value->TryGetObject(Entry) && *Entry && (*Entry)->TryGetStringField(TEXT("Name"), Candidate) &&
		           Candidate == Name;
	    });
	auto Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("Name"), Name);
	Entry->SetBoolField(TEXT("Enabled"), true);
	Plugins.Add(MakeShared<FJsonValueObject>(MoveTemp(Entry)));
}

bool HasMobileSDK(const FString& Project, const FModCookTarget& Target, const FString& TargetWork, double Deadline)
{
	// Android can register a cook flavor without an installed SDK. Ask UBT for the underlying platform.
	IDesktopPlatform* Desktop = FDesktopPlatformModule::TryGet();
	if (!Desktop || FPlatformTime::Seconds() >= Deadline)
	{
		return false;
	}
	const FString Log = FPaths::ConvertRelativePathToFull(TargetWork / TEXT("PlatformSDK.log"));
	const FString Arguments = FString::Printf(TEXT("-Mode=ValidatePlatforms -Platforms=%s -Project=\"%s\" -Log=\"%s\""),
	                                          Target.Platform, *Project, *Log);
	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	FProcHandle Process = Desktop->InvokeUnrealBuildToolAsync(Arguments, *GLog, ReadPipe, WritePipe, true);
	if (!Process.IsValid())
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FPlatformProcess::CloseProc(Process);
	};
	while (FPlatformProcess::IsProcRunning(Process))
	{
		if (FPlatformTime::Seconds() >= Deadline)
		{
			FPlatformProcess::TerminateProc(Process, true);
			return false;
		}
		FPlatformProcess::Sleep(0.05f);
	}
	// ValidatePlatforms also exits successfully for missing or incompatible SDKs.
	int32 ExitCode = INDEX_NONE;
	FString Report;
	return FPlatformProcess::GetProcReturnCode(Process, &ExitCode) && ExitCode == 0 &&
	       FFileHelper::LoadFileToString(Report, *Log) &&
	       Report.Contains(FString::Printf(TEXT("##PlatformValidate: %s VALID"), Target.Platform),
	                       ESearchCase::CaseSensitive);
}

const ITargetPlatform* AvailablePlatform(const FModCookTarget& Target)
{
	if (FCString::Strcmp(Target.Platform, TEXT("IOS")) == 0 && !PLATFORM_MAC)
	{
		return nullptr;
	}
	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().FindTargetPlatform(Target.CookPlatform);
	FString Documentation;
	return Platform && Platform->IsSdkInstalled(false, Documentation) ? Platform : nullptr;
}

bool PrepareCookPlatform(const FString& Project, const FModCookTarget& Target, const FString& TargetWork,
                         double Deadline, FString& OutContainerFlags)
{
	const bool bIOS = FCString::Strcmp(Target.Platform, TEXT("IOS")) == 0;
	const bool bAndroid = FCString::Strcmp(Target.Platform, TEXT("Android")) == 0;
	// The cook can run unattended or after the Editor's SDK registrations have changed.
	const ITargetPlatform* Platform = AvailablePlatform(Target);
	if (!Platform)
	{
		UE_LOG(LogModProjectCook, Error, TEXT("Install UE platform support and the SDK for %s on a compatible host."),
		       *Target.Name());
		return false;
	}
	if (!bIOS && !bAndroid)
	{
		return true;
	}
	if (!HasMobileSDK(Project, Target, TargetWork, Deadline))
	{
		UE_LOG(LogModProjectCook, Error, TEXT("UnrealBuildTool could not confirm a compatible %s SDK for %s. ")
		                                 TEXT("Check the installed SDK and toolchain in Unreal Engine."),
		       Target.Platform, Target.CookPlatform);
		return false;
	}

	// UAT uses the ini platform for container options, even when cooking a texture format such as Android_ASTC.
	OutContainerFlags = FString::Printf(TEXT(" -platform=%s -patchpaddingalign=0"), *Platform->IniPlatformName());
	FConfigCacheIni* Config = Platform->GetConfigSystem();
	bool bMapped = false;
	int32 Alignment = 0;
	if (Config && Config->GetBool(TEXT("MemoryMappedFiles"), TEXT("Enable"), bMapped, GEngineIni) && bMapped &&
	    Config->GetInt(TEXT("MemoryMappedFiles"), TEXT("Alignment"), Alignment, GEngineIni) && Alignment > 0)
	{
		OutContainerFlags.Appendf(TEXT(" -AlignForMemoryMapping=%d"), Alignment);
	}
	return true;
}

bool WriteContainers(const FString& Project, const FString& Plugin, const FString& ModPath, const FString& TargetWork,
                     const FString& Cooked, const FString& StageRoot, const FString& ContainerFlags, bool bIoStore,
                     double Deadline)
{
	const FString UnrealPak = FPaths::ConvertRelativePathToFull(
	    FPlatformProcess::GenerateApplicationPath(TEXT("UnrealPak"), EBuildConfiguration::Development));
	const FString CookedMod = Cooked / ModPath;
	const FString Mount = TEXT("../../../") + ModPath;
	const FString Registry = CookedMod / TEXT("AssetRegistry.bin");
	const FString Output = StageRoot / ModPath / TEXT("Content/Paks");
	const FString ContainerName = FPaths::GetBaseFilename(Plugin);
	auto& Files = IFileManager::Get();
	if (!FPaths::FileExists(UnrealPak))
	{
		UE_LOG(LogModProjectCook, Error, TEXT("UnrealPak is unavailable for the current editor host."));
		return false;
	}
	if (!FPaths::FileExists(Registry) || !Files.MakeDirectory(*Output, true))
	{
		UE_LOG(LogModProjectCook, Error, TEXT("Expected the cooked registry at '%s' and a writable stage at '%s'."),
		       *Registry, *Output);
		return false;
	}
	FString PakList = FString::Printf(TEXT("\"%s\" \"%s/AssetRegistry.bin\"\n"), *Registry, *Mount);
	FString IoList;
	TArray<FString> Content;
	Files.FindFilesRecursive(Content, *(CookedMod / TEXT("Content")), TEXT("*"), true, false);
	Content.Sort();
	for (const FString& File : Content)
	{
		FString Relative = File;
		FPaths::NormalizeFilename(Relative);
		if (!FPaths::MakePathRelativeTo(Relative, *(CookedMod + TEXT("/"))) ||
		    !PackageWire::ValidRelativePath(Relative) || PackageWire::IsExecutableOrContainer(Relative) ||
		    !Relative.StartsWith(TEXT("Content/"), ESearchCase::CaseSensitive) || Relative.Contains(TEXT("\"")) ||
		    Relative.Contains(TEXT("\r")) || Relative.Contains(TEXT("\n")))
		{
			return false;
		}
		const FString Extension = FPaths::GetExtension(File).ToLower();
		if (bIoStore && Extension == TEXT("uexp"))
		{
			// IoStore reads exports through their package-store entry.
			continue;
		}
		const bool bIoFile =
		    bIoStore && (Extension == TEXT("uasset") || Extension == TEXT("umap") || Extension == TEXT("ubulk") ||
		                 Extension == TEXT("uptnl") || Extension == TEXT("ushaderbytecode"));
		FString& List = bIoFile ? IoList : PakList;
		const bool bSkipCompression = Relative.EndsWith(TEXT(".m.ubulk")) || Extension == TEXT("metallib") ||
		                              Extension == TEXT("ushaderbytecode");
		List += FString::Printf(TEXT("\"%s\" \"%s/%s\"%s\n"), *File, *Mount, *Relative,
		                        bSkipCompression ? TEXT("") : TEXT(" -compress"));
	}
	const FString Pak = Output / (ContainerName + TEXT(".pak"));
	const FString PakResponse = TargetWork / TEXT("PakFiles.txt");
	const FString PakCommand = FString::Printf(TEXT("\"%s\" -Create=\"%s\" -unattended%s"), *Pak, *PakResponse,
	                                           *ContainerFlags);
	if (Content.IsEmpty() || !SaveResponse(PakResponse, PakList) ||
	    !RunPackagingProcess(UnrealPak, PakCommand, Deadline, TargetWork))
	{
		return false;
	}
	if (!bIoStore)
	{
		return true;
	}
	const FString Toc = Output / (ContainerName + TEXT(".utoc"));
	const FString Metadata = CookedMod / TEXT("Metadata");
	const FString PackageStore = Metadata / TEXT("packagestore.manifest");
	const FString ScriptObjects = Metadata / TEXT("scriptobjects.bin");
	const FString IoResponse = TargetWork / TEXT("IoStoreFiles.txt");
	const FString Commands = TargetWork / TEXT("IoStoreCommands.txt");
	const FString IoCommand = FString::Printf(TEXT("-Output=\"%s\" -ContainerName=%s -ResponseFile=\"%s\"\n"), *Toc,
	                                          *ContainerName, *IoResponse);
	const FString Arguments = FString::Printf(
	    TEXT("\"%s\" -CreateDLCContainer=\"%s\" -PackageStoreManifest=\"%s\" -CookedDirectory=\"%s\" ")
	        TEXT("-Commands=\"%s\" -ScriptObjects=\"%s\" -WriteBackMetadataToAssetRegistry=Disabled -unattended%s"),
	    *Project, *Plugin, *PackageStore, *Cooked, *Commands, *ScriptObjects, *ContainerFlags);
	return !IoList.IsEmpty() && FPaths::FileExists(PackageStore) && FPaths::FileExists(ScriptObjects) &&
	       SaveResponse(IoResponse, IoList) && SaveResponse(Commands, IoCommand) &&
	       RunPackagingProcess(UnrealPak, Arguments, Deadline, TargetWork);
}
} // namespace

bool IsModCookTargetAvailable(const FModCookTarget& Target)
{
	return AvailablePlatform(Target) != nullptr;
}

bool PrepareModCookProject(const FString& WorkDirectory, const FString& ModName, const FString& SDKDirectory,
                           FString& OutProject)
{
	const FString SourceProject = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
	const FString SourceRoot = FPaths::GetPath(SourceProject);
	FString Text;
	TSharedPtr<FJsonObject> Project;
	if (!FFileHelper::LoadFileToString(Text, *SourceProject) ||
	    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Project) || !Project)
	{
		return false;
	}
	TArray<TSharedPtr<FJsonValue>> Directories;
	TSet<FString> Seen;
	const auto AddPluginDirectory = [&](FString Directory)
	{
		Directory = FPaths::ConvertRelativePathToFull(SourceRoot, Directory);
		if (FPaths::DirectoryExists(Directory) && !Seen.Contains(Directory))
		{
			Seen.Add(Directory);
			Directories.Add(MakeShared<FJsonValueString>(MoveTemp(Directory)));
		}
	};
	const TArray<TSharedPtr<FJsonValue>>* Existing = nullptr;
	if (Project->TryGetArrayField(TEXT("AdditionalPluginDirectories"), Existing))
	{
		for (const auto& Value : *Existing)
		{
			AddPluginDirectory(Value->AsString());
		}
	}
	AddPluginDirectory(SourceRoot / TEXT("Plugins"));
	Project->SetArrayField(TEXT("AdditionalPluginDirectories"), MoveTemp(Directories));

	TArray<TSharedPtr<FJsonValue>> Plugins;
	if (Project->TryGetArrayField(TEXT("Plugins"), Existing))
	{
		Plugins = *Existing;
	}
	const auto SDK = IPluginManager::Get().GetModuleOwnerPlugin(TEXT("DevelopmentEditor"));
	if (!SDK)
	{
		return false;
	}
	const FString StagedSDK = WorkDirectory / TEXT("Plugins") / SDK->GetName();
	const FString SDKDescriptor = SDK->GetDescriptorFileName();
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	if (!IFileManager::Get().MakeDirectory(*StagedSDK, true) ||
	    !Files.CopyFile(*(StagedSDK / FPaths::GetCleanFilename(SDKDescriptor)), *SDKDescriptor) ||
	    !Files.CopyDirectoryTree(*(StagedSDK / TEXT("Binaries")), *(SDKDirectory / TEXT("Binaries")), false))
	{
		return false;
	}
	EnablePlugin(Plugins, ModName);
	EnablePlugin(Plugins, SDK->GetName());
	Project->SetArrayField(TEXT("Plugins"), MoveTemp(Plugins));

	// Author C++ is compiled into the shared WASM entry. The cook uses the SDK's reflected classes.
	Project->RemoveField(TEXT("Modules"));
	const FString Config = SourceRoot / TEXT("Config");
	if (Files.DirectoryExists(*Config) && !Files.CopyDirectoryTree(*(WorkDirectory / TEXT("Config")), *Config, false))
	{
		return false;
	}
	OutProject = WorkDirectory / FPaths::GetCleanFilename(SourceProject);
	return FFileHelper::SaveStringToFile(PackageJson(Project.ToSharedRef()), *OutProject,
	                                     FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

bool CookModTarget(const FString& Project, const FString& ModName, const FModCookTarget& Target,
                   bool bIoStore, const FString& TargetWork, double Deadline, FString& OutStage)
{
	FString ContainerFlags;
	if (!IFileManager::Get().MakeDirectory(*TargetWork, true) ||
	    !PrepareCookPlatform(Project, Target, TargetWork, Deadline, ContainerFlags))
	{
		return false;
	}
	const FString ProjectRoot = FPaths::GetPath(Project);
	const FString Plugin = ProjectRoot / TEXT("Plugins") / ModName / (ModName + TEXT(".uplugin"));
	const FString Cooked = TargetWork / TEXT("Cooked") / Target.CookPlatform;
	const FString EmptyRelease = TargetWork / TEXT("EmptyRelease");
	const FString Editor = FPaths::ConvertRelativePathToFull(FPlatformProcess::ExecutablePath());
	OutStage = TargetWork / TEXT("Stage");
	FString CookerFlags = TEXT("-CookAgainstFixedBase -AllowUncookedAssetReferences -errorOnEngineContentUse");
#if PLATFORM_MAC
	CookerFlags += FString(TEXT(" ")) + MacHeadlessEditorArguments;
#endif
	// The cooker uses its DLC rules to select the private Mod mount. Its base contains zero cooked packages.
	const FString Arguments = FString::Printf(
	    TEXT("\"%s\" -run=Cook -TargetPlatform=%s -outputdir=\"%s\" -dlcname=%s -basedonreleaseversion=Mod ") TEXT(
	        "-basedonreleaseversionroot=\"%s\" -unversioned -SkipZenStore -unattended -stdout -UTF8Output -nop4 %s"),
	    *Project, Target.CookPlatform, *Cooked, *ModName, *EmptyRelease, *CookerFlags);
	const FString ModPath = FPaths::GetBaseFilename(Project) / TEXT("Plugins") / ModName;
	return RunPackagingProcess(Editor, Arguments, Deadline, ProjectRoot) &&
	       WriteContainers(Project, Plugin, ModPath, TargetWork, Cooked, OutStage, ContainerFlags, bIoStore,
	                       Deadline);
}
} // namespace Mod::Editor
