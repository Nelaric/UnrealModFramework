// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveRelease.cpp
 * @brief Resolves the running game's target and validates the release in
 * each UMFMOD cook profile.
 */
#include "ModArchiveReader.h"

#include "Algo/AllOf.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "Misc/EngineVersion.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ModPackageExtensions.h"

#if PLATFORM_ANDROID
#include "PixelFormat.h"

// UE writes the actual packaged flavors into GameActivity metadata during Android deployment.
extern FString AndroidThunkCpp_GetMetaDataString(const FString& Key);
#endif

namespace Mod::Loader::Private::Archive
{
static bool HasText(const FJsonObject& Object, const TCHAR* Key, FStringView Expected)
{
	FString Value;
	return Object.HasTypedField<EJson::String>(Key) && Object.TryGetStringField(Key, Value) &&
	       FStringView(Value).Equals(Expected, ESearchCase::CaseSensitive);
}

bool IsSchema(const FJsonObject& Object, const TCHAR* Format, uint8 ExpectedVersion)
{
	double Version = 0;
	return HasText(Object, TEXT("format"), Format) && Object.HasTypedField<EJson::Number>(TEXT("schemaVersion")) &&
	       Object.TryGetNumberField(TEXT("schemaVersion"), Version) && Version == ExpectedVersion;
}

namespace
{
bool CheckRelease(const FJsonObject& Release, const FTargetSpec& Target)
{
	FString Version, EngineBuild, SDKVersion, Team;
	if (!Release.HasTypedField<EJson::String>(TEXT("engineVersion")) ||
	    !Release.HasTypedField<EJson::String>(TEXT("sdkVersion")) ||
	    !Release.HasTypedField<EJson::String>(TEXT("baseReleaseVersion")) ||
	    !Release.HasTypedField<EJson::String>(TEXT("macTeamId")) ||
	    (Release.HasField(TEXT("gameProjectId")) && !Release.HasTypedField<EJson::String>(TEXT("gameProjectId"))) ||
	    !Release.TryGetStringField(TEXT("engineVersion"), EngineBuild) ||
	    !Release.TryGetStringField(TEXT("sdkVersion"), SDKVersion) || SDKVersion.IsEmpty() ||
	    !Release.TryGetStringField(TEXT("macTeamId"), Team) ||
	    (!Team.IsEmpty() &&
	     (Target.Image != Native::EImageFormat::MachO || Team.Len() != 10 ||
	      !Algo::AllOf(Team, [](TCHAR Ch) { return (Ch >= '0' && Ch <= '9') || (Ch >= 'A' && Ch <= 'Z'); }))))
	{
		return false;
	}
	return (IsSchema(Release, TEXT("UMF.GameRelease"), 0) || IsSchema(Release, TEXT("UMF.GameRelease"), 2)) &&
	       HasText(Release, TEXT("targetPlatform"), Target.Platform) &&
	       HasText(Release, TEXT("targetArchitecture"), Target.Architecture) &&
	       HasText(Release, TEXT("cookPlatform"), Target.CookPlatform) &&
	       (HasText(Release, TEXT("backend"), TEXT("Pak")) || HasText(Release, TEXT("backend"), TEXT("IoStore"))) &&
	       (HasText(Release, TEXT("cookConfiguration"), TEXT("Shipping")) ||
	        HasText(Release, TEXT("cookConfiguration"), TEXT("Development"))) &&
	       Release.TryGetStringField(TEXT("baseReleaseVersion"), Version) && IsIdentifier(Version) &&
	       !EngineBuild.IsEmpty();
}

bool MatchesEngine(const FJsonObject& Release)
{
	// Published builds may append the changelist and branch after the patch version.
	const FString EngineBuild = Release.GetStringField(TEXT("engineVersion"));
	const FString EngineVersion = FEngineVersion::Current().ToString(EVersionComponent::Patch);
	return EngineBuild.Equals(EngineVersion, ESearchCase::CaseSensitive) ||
	       EngineBuild.StartsWith(EngineVersion + TEXT("-"), ESearchCase::CaseSensitive);
}

FString InstalledProjectId()
{
	FString Value;
	FGuid ProjectId;
	if (GConfig &&
	    GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectID"), Value, GGameIni) &&
	    FGuid::Parse(Value, ProjectId) && ProjectId.IsValid())
	{
		return ProjectId.ToString(EGuidFormats::Digits).ToLower();
	}
	return FString(FApp::GetProjectName()).ToLower();
}

FString InstalledProjectVersion()
{
	FString Version;
	if (GConfig &&
	    GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), Version,
	                       GGameIni) &&
	    IsIdentifier(Version))
	{
		return Version;
	}
	return TEXT(UMF_AUTHOR_SDK_VERSION);
}

TSharedRef<FJsonObject> MakeIndependentHostRelease(const FTargetSpec& Target)
{
	bool bIoStore = true;
	if (GConfig)
	{
		GConfig->GetBool(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bUseIoStore"), bIoStore, GGameIni);
	}
	const auto Release = MakeShared<FJsonObject>();
	Release->SetStringField(TEXT("format"), TEXT("UMF.GameRelease"));
	Release->SetNumberField(TEXT("schemaVersion"), 0);
	Release->SetStringField(TEXT("gameProjectId"), InstalledProjectId());
	Release->SetStringField(TEXT("baseReleaseVersion"), InstalledProjectVersion());
	Release->SetStringField(TEXT("sdkVersion"), TEXT(UMF_AUTHOR_SDK_VERSION));
	Release->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString());
	Release->SetStringField(TEXT("targetPlatform"), Target.Platform);
	Release->SetStringField(TEXT("targetArchitecture"), Target.Architecture);
	Release->SetStringField(TEXT("cookPlatform"), Target.CookPlatform);
	Release->SetStringField(TEXT("cookConfiguration"), UE_BUILD_SHIPPING ? TEXT("Shipping") : TEXT("Development"));
	Release->SetStringField(TEXT("backend"), bIoStore ? TEXT("IoStore") : TEXT("Pak"));
	Release->SetStringField(TEXT("macTeamId"), TEXT(""));
	return Release;
}

bool MatchesReleaseVersions(const FJsonObject& Host, const FJsonObject& Game, FLoadResult& Result)
{
	FString ProjectId;
	const bool bIndependent = Game.TryGetStringField(TEXT("gameProjectId"), ProjectId);
	if (bIndependent && (ProjectId.IsEmpty() || ProjectId != InstalledProjectId()))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("The package was built for a different game project."));
	}
	const TSharedPtr<FJsonObject>* Compatibility = nullptr;
	if (Host.HasField(TEXT("compatibility")) &&
	    (!Host.TryGetObjectField(TEXT("compatibility"), Compatibility) || !*Compatibility))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Invalid installed Game release compatibility ranges."));
	}
	for (const TCHAR* Field : {TEXT("baseReleaseVersion"), TEXT("sdkVersion")})
	{
		const FString Version = Game.GetStringField(Field);
		// A published release can use a version independent of ProjectVersion.
		// MakeIndependentHostRelease supplies the project fallback only when no release file exists.
		bool bMatches = HasText(Host, Field, Version);
		if (Compatibility && (*Compatibility)->HasField(Field))
		{
			const TSharedPtr<FJsonObject>* Bounds = nullptr;
			FVersionRange Range;
			bMatches = (*Compatibility)->TryGetObjectField(Field, Bounds) && *Bounds &&
			           ReadVersionRange(**Bounds, Range) && (!Range.Minimum.IsEmpty() || !Range.Before.IsEmpty()) &&
			           Range.Contains(Version);
		}
		if (!bMatches)
		{
			return Fail(Result, ELoadError::Incompatible,
			            FString::Printf(TEXT("The package %s %s is outside the installed Game's supported versions."),
			                            Field, *Version));
		}
	}
	return true;
}

FString HostPlatform()
{
#if PLATFORM_WINDOWS
	return TEXT("Win64");
#else
	return ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName());
#endif
}

FString HostReleaseFile(const FString& Platform)
{
#if PLATFORM_ANDROID
	// The game has no standalone executable directory in an APK.
	return FPaths::ProjectDir() / TEXT("Binaries") / Platform / TEXT("ModRuntimeRelease.json");
#elif PLATFORM_IOS
	// The iOS physical platform file resolves ~/ relative to the read-only application bundle.
	return TEXT("~/ModRuntimeRelease.json");
#else
	FString Directory = FPlatformProperties::RequiresCookedData() ? FPaths::GetPath(FPlatformProcess::ExecutablePath())
	                                                              : FPaths::ProjectDir() / TEXT("Binaries") / Platform;
#if PLATFORM_MAC
	if (FPlatformProperties::RequiresCookedData() && FPaths::GetCleanFilename(Directory) == TEXT("MacOS"))
	{
		Directory = FPaths::GetPath(Directory) / TEXT("Resources");
	}
#endif
	return Directory / TEXT("ModRuntimeRelease.json");
#endif
}

FString HostCookPlatform(const TSharedPtr<FJsonObject>& Release)
{
#if PLATFORM_ANDROID
	// An ASTC-capable device can still be running an ETC2-only game. Intersect the game's
	// packaged flavors with the initialized RHI formats before applying the target table order.
	FString Declared;
	if (Release && !Release->TryGetStringField(TEXT("cookPlatform"), Declared))
	{
		return {};
	}
	const FString Cooked = AndroidThunkCpp_GetMetaDataString(TEXT("com.epicgames.unreal.GameActivity.CookedFlavors"));
	TArray<FString> Flavors;
	Cooked.ParseIntoArray(Flavors, TEXT(","), true);
	if (Flavors.IsEmpty())
	{
		return Declared;
	}
	if (Flavors.Contains(TEXT("ASTC")) && GPixelFormats[PF_ASTC_4x4].Supported &&
	    (Declared.IsEmpty() || Declared == TEXT("Android_ASTC")))
	{
		return TEXT("Android_ASTC");
	}
	if (Flavors.Contains(TEXT("ETC2")) && GPixelFormats[PF_ETC2_RGB].Supported &&
	    (Declared.IsEmpty() || Declared == TEXT("Android_ETC2")))
	{
		return TEXT("Android_ETC2");
	}
	return {};
#elif WITH_EDITOR
	return ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName());
#else
	return ANSI_TO_TCHAR(FPlatformProperties::PlatformName());
#endif
}

int32 FindTarget(const FString& Platform, const FString& Architecture, const FString& CookPlatform)
{
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Targets); ++Index)
	{
		const FTargetSpec& Target = Targets[Index];
		if (Platform.Equals(Target.Platform, ESearchCase::CaseSensitive) &&
		    Architecture.Equals(Target.Architecture, ESearchCase::CaseSensitive) &&
		    CookPlatform.Equals(Target.CookPlatform, ESearchCase::CaseSensitive))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool ReadReleaseFile(IPlatformFile& Files, const FString& Path, TSharedPtr<FJsonObject>& Release)
{
	TUniquePtr<IFileHandle> File(Files.OpenRead(*Path));
	const int64 Size = File ? File->Size() : 0;
	if (Size <= 0 || Size > 64 * 1024)
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	return File->Read(Bytes.GetData(), Size) && ReadObject(Bytes, Release);
}
} // namespace

bool ReadHostRelease(FHostRelease& Host, FString& Error)
{
	const FString Platform = HostPlatform();
	const FString File = HostReleaseFile(Platform);
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (Files.FileExists(*File) && !ReadReleaseFile(Files, File, Host.Release))
	{
		Error = TEXT("Could not read the installed ModRuntimeRelease.json.");
		return false;
	}

	const FString CookPlatform = HostCookPlatform(Host.Release);
	Host.TargetIndex = FindTarget(Platform, Native::GetHostArchitecture(), CookPlatform);
	if (Host.TargetIndex == INDEX_NONE)
	{
		Error = FString::Printf(TEXT("Unsupported host target %s/%s or unresolved cook platform '%s'."), *Platform,
		                        Native::GetHostArchitecture(), *CookPlatform);
		return false;
	}
	const FTargetSpec& Target = Targets[Host.TargetIndex];
	if (!Host.Release)
	{
		Host.Release = MakeIndependentHostRelease(Target);
	}
	else if (!CheckRelease(*Host.Release, Target) || !MatchesEngine(*Host.Release) ||
	         (FPlatformProperties::RequiresCookedData() &&
	          !HasText(*Host.Release, TEXT("cookConfiguration"),
	                   UE_BUILD_SHIPPING ? TEXT("Shipping") : TEXT("Development"))))
	{
		Error = TEXT("ModRuntimeRelease.json does not describe the running game build or cook target.");
		return false;
	}
	return true;
}

bool ReadProfile(const FJsonObject& Group, const FHostRelease& Host, FArchiveContents& Contents, FLoadResult& Result)
{
	const bool bV6 = Result.Package.Guid.IsValid();
	FString Text;
	TSharedPtr<FJsonObject> Profile;
	const TSharedPtr<FJsonObject>* Game = nullptr;
	if ((bV6 && Group.Values.Num() != 2) || !Group.HasTypedField<EJson::String>(TEXT("profile")) ||
	    !Group.TryGetStringField(TEXT("profile"), Text) || Text.Len() > 128 * 1024 || !ReadJsonText(Text, Profile) ||
	    (bV6 && Profile->Values.Num() != 1) || !Profile->TryGetObjectField(TEXT("release"), Game) || !*Game)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Missing or invalid cook profile."));
	}
	FString Platform, Architecture, CookPlatform;
	if (!(*Game)->TryGetStringField(TEXT("targetPlatform"), Platform) ||
	    !(*Game)->TryGetStringField(TEXT("targetArchitecture"), Architecture) ||
	    !(*Game)->TryGetStringField(TEXT("cookPlatform"), CookPlatform))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Incomplete platform, architecture or cook platform."));
	}
	Contents.TargetIndex = FindTarget(Platform, Architecture, CookPlatform);
	if (Contents.TargetIndex == INDEX_NONE)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The cook profile declares an unsupported target."));
	}
	const FTargetSpec& Spec = Targets[Contents.TargetIndex];
	if (Spec.Image == Native::EImageFormat::None && (!bV6 || Result.Package.bDeclaresNative))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Mobile targets require a content-only v6 package."));
	}
	if (!CheckRelease(**Game, Spec) || (!bV6 && !MatchesEngine(**Game)))
	{
		return Fail(Result, ELoadError::InvalidArchive,
		            FString::Printf(TEXT("Missing or invalid cook profile for %s/%s (%s)."), Spec.Platform,
		                            Spec.Architecture, Spec.CookPlatform));
	}
	if (bV6 && !MatchesEngine(**Game))
	{
		return Fail(Result, ELoadError::Incompatible,
		            FString::Printf(TEXT("The %s target requires Unreal Engine %s. The game uses %s."),
		                            Spec.CookPlatform, *(*Game)->GetStringField(TEXT("engineVersion")),
		                            *FEngineVersion::Current().ToString(EVersionComponent::Patch)));
	}
	const bool bIndependent = (*Game)->HasField(TEXT("gameProjectId"));
	if (bIndependent && (*Game)->GetStringField(TEXT("gameProjectId")).IsEmpty())
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The target game project identity is empty."));
	}
	if (Contents.TargetIndex == Host.TargetIndex)
	{
		if (Host.Release->HasField(TEXT("gameProjectId")) && !bIndependent)
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("This package needs the matching legacy game release."));
		}
		if (!MatchesReleaseVersions(*Host.Release, **Game, Result))
		{
			return false;
		}
		if (!HasText(**Game, TEXT("backend"), Host.Release->GetStringField(TEXT("backend"))))
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("The cooked backend differs from the installed game."));
		}
	}
	Contents.Prepared.Backend = HasText(**Game, TEXT("backend"), TEXT("Pak")) ? EBackend::Pak : EBackend::IoStore;
	Contents.bIndependentCook = bIndependent;
	if (Result.Package.bDeclaresNative && Contents.Prepared.Backend != EBackend::Pak && !bIndependent)
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Legacy native extensions require Pak releases."));
	}
	return true;
}
} // namespace Mod::Loader::Private::Archive

bool Mod::Loader::Private::ReadHostBackend(EBackend& OutBackend, FString& Error)
{
	Archive::FHostRelease Host;
	if (!Archive::ReadHostRelease(Host, Error))
	{
		return false;
	}
	OutBackend = Archive::HasText(*Host.Release, TEXT("backend"), TEXT("Pak")) ? EBackend::Pak : EBackend::IoStore;
	return true;
}

bool Mod::Loader::IModLoaderModule::ReadGameplayRelease(FGameplayRelease& OutRelease)
{
	Private::Archive::FHostRelease Host;
	FString Error;
	if (!Private::Archive::ReadHostRelease(Host, Error))
	{
		return false;
	}
	FString Digest;
	if (GConfig)
	{
		GConfig->GetString(TEXT("ModLoader"), TEXT("NetworkBaseCompatibilitySha256"), Digest, Mod::GameModIni());
	}
	if (Digest.IsEmpty())
	{
		Host.Release->TryGetStringField(TEXT("baseRegistrySha256"), Digest);
	}
	Digest.ToLowerInline();
	if (!Private::Archive::IsDigest(Digest))
	{
		return false;
	}
	OutRelease = {Host.Release->GetStringField(TEXT("baseReleaseVersion")), MoveTemp(Digest)};
	return true;
}
