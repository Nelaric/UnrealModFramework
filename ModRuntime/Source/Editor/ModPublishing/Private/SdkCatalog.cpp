// Copyright (c) 2026 Nelaric Contributors
/** @file SdkCatalog.cpp
 * @brief Reads ModSDKTool's copy-ready plugin layout and copies only its
 * explicitly inventoried files.
 */
#include "SdkCatalog.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/EngineVersion.h"
#include "PublishingFiles.h"

#include <filesystem>

namespace Mod::Publishing::Sdk
{
namespace
{
FString EditorPlatform()
{
	return FPlatformProcess::GetBinariesSubdirectory();
}

FString EditorArchitecture()
{
#if PLATFORM_CPU_ARM_FAMILY
	return TEXT("arm64");
#else
	return TEXT("x64");
#endif
}

FString CurrentBuildId()
{
	const FString Modules = FPaths::EngineDir() / TEXT("Binaries") / EditorPlatform() / TEXT("UnrealEditor.modules");
	TSharedPtr<FJsonObject> Object;
	FString Id, Error;
	if (Files::ReadObject(Modules, Object, Error))
	{
		Object->TryGetStringField(TEXT("BuildId"), Id);
	}
	return Id;
}

bool ReadManifest(const FJsonObject& Manifest, FModSdkRelease& Release)
{
	const TSharedPtr<FJsonObject>* Game = nullptr;
	const TSharedPtr<FJsonObject>* Editor = nullptr;
	FString Format;
	if (!Manifest.TryGetStringField(TEXT("format"), Format) || Format != TEXT("UMF.ModSdkBundle") ||
	    !Manifest.TryGetStringField(TEXT("pluginName"), Release.PluginName) || !IsPluginName(Release.PluginName) ||
	    !Manifest.TryGetStringField(TEXT("sdkVersion"), Release.Version) || !IsVersion(Release.Version) ||
	    !Manifest.TryGetObjectField(TEXT("game"), Game) || !Manifest.TryGetObjectField(TEXT("editor"), Editor) ||
	    !(*Editor)->TryGetStringField(TEXT("platform"), Release.EditorPlatform) ||
	    !(*Editor)->TryGetStringField(TEXT("architecture"), Release.EditorArchitecture) ||
	    !(*Editor)->TryGetStringField(TEXT("buildId"), Release.EditorBuildId) || Release.EditorBuildId.IsEmpty())
	{
		return false;
	}
	if (!(*Game)->TryGetStringField(TEXT("projectId"), Release.GameId) || Release.GameId.IsEmpty())
	{
		(*Game)->TryGetStringField(TEXT("projectName"), Release.GameId);
	}
	if (!(*Game)->TryGetStringField(TEXT("version"), Release.GameVersion) || Release.GameVersion.IsEmpty())
	{
		// The author package builder uses the SDK version for games without a release version.
		Release.GameVersion = Release.Version;
	}
	// Original copy-ready manifests carry the Editor build ID. Publication binds it to the matching UE patch.
	Release.EngineVersion = FEngineVersion::Current().ToString(EVersionComponent::Patch);
	return !Release.GameId.IsEmpty();
}

bool ReadInventory(const FJsonObject& Manifest, FBundle& Bundle)
{
	const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
	if (!Manifest.TryGetArrayField(TEXT("files"), Files) || Files->IsEmpty())
	{
		return false;
	}
	TSet<FString> Names;
	for (const TSharedPtr<FJsonValue>& Value : *Files)
	{
		const TSharedPtr<FJsonObject>* Record = nullptr;
		FString Path;
		if (!Value->TryGetObject(Record) || !(*Record)->TryGetStringField(TEXT("path"), Path))
		{
			return false;
		}
		Path.ReplaceInline(TEXT("\\"), TEXT("/"));
		const FString Folded = Path.ToLower();
		if (Path.IsEmpty() || !FPaths::IsRelative(Path) || Path.StartsWith(TEXT("/")) || Path.Contains(TEXT(":")) ||
		    Path.Contains(TEXT("//")) || (TEXT("/") + Path + TEXT("/")).Contains(TEXT("/../")) ||
		    (TEXT("/") + Path + TEXT("/")).Contains(TEXT("/./")) || Folded == TEXT("manifest.json") ||
		    Folded == TEXT("distribution.json") || Names.Contains(Folded))
		{
			return false;
		}
		Names.Add(Folded);
		Bundle.Inventory.Add(MoveTemp(Path));
	}
	return Bundle.Inventory.Contains(Bundle.Release.PluginName + TEXT(".uplugin"));
}

bool ReadDistribution(FBundle& Bundle, FString& Error)
{
	const FString Path = Bundle.Root / TEXT("Distribution.json");
	if (!FPaths::FileExists(Path))
	{
		return true;
	}
	FModSdkRelease Descriptor;
	if (!Files::Read(Path, Descriptor, Error))
	{
		return false;
	}
	const FModSdkRelease& Release = Bundle.Release;
	if (Descriptor.PluginName != Release.PluginName || Descriptor.Version != Release.Version ||
	    Descriptor.GameId != Release.GameId || Descriptor.GameVersion != Release.GameVersion ||
	    Descriptor.EditorBuildId != Release.EditorBuildId || Descriptor.EditorPlatform != Release.EditorPlatform ||
	    Descriptor.EditorArchitecture != Release.EditorArchitecture || Descriptor.EngineVersion.IsEmpty() ||
	    !Descriptor.ProjectDependencies.IsEmpty())
	{
		Error = TEXT("Distribution metadata does not match the SDK manifest in ") + Bundle.Root;
		return false;
	}
	Bundle.Release = MoveTemp(Descriptor);
	return true;
}

std::filesystem::path NativePath(const FString& Path)
{
#if PLATFORM_WINDOWS
	return std::filesystem::path(*Path);
#else
	return std::filesystem::path(TCHAR_TO_UTF8(*Path));
#endif
}

bool CopyInventoryFile(const std::filesystem::path& Source, const FString& Destination, const FString& Relative)
{
	// Refuse link traversal when the publisher's inventory references files outside the selected bundle.
	std::error_code Status;
	const auto Input = Source / NativePath(Relative);
	const auto Resolved = std::filesystem::canonical(Input, Status);
	if (Status || Resolved != Input.lexically_normal())
	{
		return false;
	}
	const FString Output = Destination / Relative;
	return IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output), true) &&
	       std::filesystem::copy_file(Resolved, NativePath(Output), std::filesystem::copy_options::none, Status);
}
} // namespace

bool IsPluginName(const FString& Name)
{
	if (Name.IsEmpty() || Name.Len() > 128 || FChar::IsDigit(Name[0]))
	{
		return false;
	}
	for (const TCHAR Character : Name)
	{
		if (Character != TEXT('_') && !(Character >= TEXT('a') && Character <= TEXT('z')) &&
		    !(Character >= TEXT('A') && Character <= TEXT('Z')) && !(Character >= TEXT('0') && Character <= TEXT('9')))
		{
			return false;
		}
	}
	return true;
}

bool IsVersion(const FString& Version)
{
	TArray<FString> Components;
	Version.ParseIntoArray(Components, TEXT("."), false);
	if (Components.Num() != 3)
	{
		return false;
	}
	for (const FString& Component : Components)
	{
		if (Component.IsEmpty() || Component.Len() > 9 || !Component.IsNumeric() || Component.StartsWith(TEXT("+")) ||
		    Component.StartsWith(TEXT("-")))
		{
			return false;
		}
	}
	return true;
}

bool IsNewer(const FString& Candidate, const FString& Current)
{
	TArray<FString> Left, Right;
	Candidate.ParseIntoArray(Left, TEXT("."));
	Current.ParseIntoArray(Right, TEXT("."));
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const int32 Difference = FCString::Atoi(*Left[Index]) - FCString::Atoi(*Right[Index]);
		if (Difference != 0)
		{
			return Difference > 0;
		}
	}
	return false;
}

FString PluginCatalog(const FString& Root, const FString& Plugin)
{
	return Root / (EditorPlatform() + TEXT("_") + EditorArchitecture()) / Plugin;
}

bool ReadBundle(const FString& Root, FBundle& Bundle, FString& Error)
{
	Bundle = FBundle();
	Bundle.Root = Root;
	TSharedPtr<FJsonObject> Manifest, Descriptor;
	if (!Files::ReadObject(Root / TEXT("Manifest.json"), Manifest, Error))
	{
		return false;
	}
	if (!ReadManifest(*Manifest, Bundle.Release) || !ReadInventory(*Manifest, Bundle))
	{
		Error = TEXT("Expected a copy-ready UMF.ModSdkBundle with a plugin inventory in ") + Root;
		return false;
	}
	if (!Files::ReadObject(Root / (Bundle.Release.PluginName + TEXT(".uplugin")), Descriptor, Error))
	{
		return false;
	}
	FString Version;
	if (!Descriptor->TryGetStringField(TEXT("VersionName"), Version) || Version != Bundle.Release.Version)
	{
		Error = TEXT("SDK plugin and manifest versions disagree in ") + Root;
		return false;
	}
	Descriptor->TryGetBoolField(TEXT("EnabledByDefault"), Bundle.bEnabledByDefault);
	return ReadDistribution(Bundle, Error);
}

bool IsCompatible(const FModSdkRelease& Release, const FString& GameId, const FString& GameVersion)
{
	static const FString BuildId = CurrentBuildId();
	return Release.EditorPlatform == EditorPlatform() && Release.EditorArchitecture == EditorArchitecture() &&
	       Release.EngineVersion == FEngineVersion::Current().ToString(EVersionComponent::Patch) &&
	       !BuildId.IsEmpty() && Release.EditorBuildId == BuildId && (GameId.IsEmpty() || Release.GameId == GameId) &&
	       (GameVersion.IsEmpty() || Release.GameVersion == GameVersion);
}

bool Stage(const FBundle& Bundle, const FString& Destination, FString& Error)
{
	std::error_code Status;
	const auto Root = std::filesystem::canonical(NativePath(Bundle.Root), Status);
	if (Status || !CopyInventoryFile(Root, Destination, TEXT("Manifest.json")))
	{
		Error = TEXT("Cannot stage SDK manifest from ") + Bundle.Root;
		return false;
	}
	for (const FString& Relative : Bundle.Inventory)
	{
		if (!CopyInventoryFile(Root, Destination, Relative))
		{
			Error = TEXT("Cannot stage SDK inventory file ") + (Bundle.Root / Relative);
			return false;
		}
	}
	return Files::Write(Destination / TEXT("Distribution.json"), Bundle.Release, Error);
}

bool ReadRelease(const FString& Catalog, const FModSdkDependency& Pin, FBundle& Bundle, FString& Error)
{
	if (!IsPluginName(Pin.PluginName) || !IsVersion(Pin.Version))
	{
		Error = TEXT("Invalid SDK plugin name or version: ") + Pin.PluginName + TEXT(" ") + Pin.Version;
		return false;
	}
	const FString Directory = PluginCatalog(Catalog, Pin.PluginName) / Pin.Version;
	if (!FPaths::FileExists(Directory / TEXT("Distribution.json")))
	{
		Error = TEXT("Missing SDK release: ") + Directory;
		return false;
	}
	if (!ReadBundle(Directory, Bundle, Error))
	{
		return false;
	}
	if (Bundle.Release.PluginName != Pin.PluginName || Bundle.Release.Version != Pin.Version)
	{
		Error = TEXT("SDK identity does not match the catalog location: ") + Directory;
		return false;
	}
	return true;
}
} // namespace Mod::Publishing::Sdk
