// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectCook.cpp
 * @brief Selects cook flavors and stages isolated DLC containers for each
 * target.
 */
#include "ModProjectCook.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ModArchiveWriter.h"
#include "ModPackageBuilder.h"
#include "ModProjectPackage.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogModCook, Log, All);

namespace Mod::Editor
{
namespace
{
bool CanCookMobileContent(const FModCookTarget& Target)
{
	// The iOS cooker needs the local Apple toolchain. Android flavors can be
	// installed independently on either supported author host.
	if (!PLATFORM_MAC && FCString::Strcmp(Target.Platform, TEXT("IOS")) == 0)
	{
		return false;
	}
	ITargetPlatformManagerModule* Manager = GetTargetPlatformManager(false);
	const ITargetPlatform* Cooker = Manager ? Manager->FindTargetPlatform(Target.CookPlatform) : nullptr;
	FString Documentation;
	return Cooker && Cooker->IsSdkInstalled(false, Documentation);
}

bool IsDesktopTargetForHost(const TCHAR* Platform)
{
#if PLATFORM_WINDOWS
	return FCString::Strcmp(Platform, TEXT("Win64")) == 0 || FCString::Strcmp(Platform, TEXT("Linux")) == 0 ||
	       FCString::Strcmp(Platform, TEXT("LinuxArm64")) == 0;
#elif PLATFORM_MAC
	return FCString::Strcmp(Platform, TEXT("Mac")) == 0;
#else
	return false;
#endif
}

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

bool WriteContainers(const FString& Project, const FString& Plugin, const FString& ModPath, const FString& TargetWork,
                     const FString& Cooked, const FString& StageRoot, bool bIoStore, double Deadline)
{
	const FString Engine = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
#if PLATFORM_WINDOWS
	const FString UnrealPak = Engine / TEXT("Binaries/Win64/UnrealPak.exe");
#else
	const FString UnrealPak = Engine / TEXT("Binaries/Mac/UnrealPak");
#endif
	const FString CookedMod = Cooked / ModPath;
	const FString Mount = TEXT("../../../") + ModPath;
	const FString Registry = CookedMod / TEXT("AssetRegistry.bin");
	const FString Output = StageRoot / ModPath / TEXT("Content/Paks");
	const FString ContainerName = FPaths::GetBaseFilename(Plugin);
	auto& Files = IFileManager::Get();
	if (!FPaths::FileExists(UnrealPak) || !FPaths::FileExists(Registry) || !Files.MakeDirectory(*Output, true))
	{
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
		List += FString::Printf(TEXT("\"%s\" \"%s/%s\" -compress\n"), *File, *Mount, *Relative);
	}
	const FString Pak = Output / (ContainerName + TEXT(".pak"));
	const FString PakResponse = TargetWork / TEXT("PakFiles.txt");
	const FString PakCommand = FString::Printf(TEXT("\"%s\" -Create=\"%s\" -unattended"), *Pak, *PakResponse);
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
	        TEXT("-Commands=\"%s\" -ScriptObjects=\"%s\" -WriteBackMetadataToAssetRegistry=Disabled -unattended"),
	    *Project, *Plugin, *PackageStore, *Cooked, *Commands, *ScriptObjects);
	return !IoList.IsEmpty() && FPaths::FileExists(PackageStore) && FPaths::FileExists(ScriptObjects) &&
	       SaveResponse(IoResponse, IoList) && SaveResponse(Commands, IoCommand) &&
	       RunPackagingProcess(UnrealPak, Arguments, Deadline, TargetWork);
}
} // namespace

bool SelectModCookTargets(const FJsonObject& Game, bool bHasNative, TArray<FModCookTarget>& OutTargets,
                          FString& OutError)
{
	OutTargets.Reset();
	TArray<FString> MobileFlavors;
	if (!bHasNative && Game.HasField(TEXT("modCookTargets")) &&
	    !Game.TryGetStringArrayField(TEXT("modCookTargets"), MobileFlavors))
	{
		OutError = TEXT("The SDK gameProject.modCookTargets field must be a string array.");
		return false;
	}

	// Iterating the catalog preserves wire order and collapses repeated SDK declarations.
	for (const FModCookTarget& Target : GetModCookTargets())
	{
		if (Target.NativeSuffix)
		{
			if (IsDesktopTargetForHost(Target.Platform))
			{
				OutTargets.Add(Target);
			}
			continue;
		}
		if (bHasNative || !MobileFlavors.Contains(Target.CookPlatform))
		{
			continue;
		}
		if (!CanCookMobileContent(Target))
		{
			UE_LOG(LogModCook, Warning, TEXT("Skipping %s because its cooker or SDK is unavailable on this host."),
			       Target.CookPlatform);
			continue;
		}
		OutTargets.Add(Target);
	}
	if (OutTargets.IsEmpty())
	{
		OutError = TEXT("No supported Mod cook targets are available on this host.");
		return false;
	}
	return true;
}

bool PrepareModCookProject(const FString& WorkDirectory, const FString& PluginName, const FString& SDKDirectory,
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
	EnablePlugin(Plugins, PluginName);
	EnablePlugin(Plugins, SDK->GetName());
	Project->SetArrayField(TEXT("Plugins"), MoveTemp(Plugins));

	// Modules declared by a C++ Mod project still need their Editor binaries during the cook.
	const TArray<TSharedPtr<FJsonValue>>* Modules = nullptr;
	const bool bHasModules = Project->TryGetArrayField(TEXT("Modules"), Modules) && !Modules->IsEmpty();
	for (const TCHAR* Directory : {TEXT("Config"), TEXT("Source"), TEXT("Binaries")})
	{
		const FString From = SourceRoot / Directory;
		if ((bHasModules || FCString::Strcmp(Directory, TEXT("Config")) == 0) && Files.DirectoryExists(*From) &&
		    !Files.CopyDirectoryTree(*(WorkDirectory / Directory), *From, false))
		{
			return false;
		}
	}
	OutProject = WorkDirectory / FPaths::GetCleanFilename(SourceProject);
	return FFileHelper::SaveStringToFile(PackageJson(Project.ToSharedRef()), *OutProject,
	                                     FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

bool CookModTarget(const FString& Project, const FString& PluginName, const FModCookTarget& Target,
                   const FJsonObject& Release, const FString& TargetWork, double Deadline, FString& OutStage)
{
	const FString ProjectRoot = FPaths::GetPath(Project);
	const FString Plugin = ProjectRoot / TEXT("Plugins") / PluginName / (PluginName + TEXT(".uplugin"));
	const FString Cooked = TargetWork / TEXT("Cooked") / Target.CookPlatform;
	const FString EmptyRelease = TargetWork / TEXT("EmptyRelease");
	const FString Editor = FPaths::ConvertRelativePathToFull(FPlatformProcess::ExecutablePath());
	OutStage = TargetWork / TEXT("Stage");
	const bool bIoStore = Release.GetStringField(TEXT("backend")) == TEXT("IoStore");
	FString CookerFlags = TEXT("-CookAgainstFixedBase -AllowUncookedAssetReferences -errorOnEngineContentUse");
#if PLATFORM_MAC
	CookerFlags += FString(TEXT(" ")) + MacHeadlessEditorArguments;
#endif
	// The cooker uses its DLC rules to select the private Mod mount. Its base contains zero cooked packages.
	const FString Arguments = FString::Printf(
	    TEXT("\"%s\" -run=Cook -TargetPlatform=%s -outputdir=\"%s\" -dlcname=%s -basedonreleaseversion=Mod ") TEXT(
	        "-basedonreleaseversionroot=\"%s\" -unversioned -SkipZenStore -unattended -stdout -UTF8Output -nop4 %s"),
	    *Project, Target.CookPlatform, *Cooked, *PluginName, *EmptyRelease, *CookerFlags);
	// Cooked files keep the original project directory. Only the plugin segment is the Mod mount.
	const FString ModPath = FPaths::GetBaseFilename(Project) / TEXT("Plugins") / PluginName;
	return RunPackagingProcess(Editor, Arguments, Deadline, ProjectRoot) &&
	       WriteContainers(Project, Plugin, ModPath, TargetWork, Cooked, OutStage / Target.CookPlatform, bIoStore,
	                       Deadline);
}
} // namespace Mod::Editor
