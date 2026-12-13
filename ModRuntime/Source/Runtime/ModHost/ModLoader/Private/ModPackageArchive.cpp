// Copyright (c) 2026 Nelaric Contributors
#include "ModPackageArchive.h"

#include "ModArchiveReader.h"
#include "ModPackageIdentity.h"
#include "ModPackageExtensions.h"

#include "Algo/AllOf.h"
#include "Algo/Count.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProperties.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "Misc/EngineVersion.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"

#if PLATFORM_IOS
#include <cstdio>
#endif

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace Mod::Loader::Private
{
namespace
{
using namespace Mod::PackageWire;
constexpr int32 MaxTrustedDigests = 4096;

/// Non-payload sections in file order with header-verified bounds.
struct FArchiveSections
{
	FArchiveLayout Layout;
	TArray<uint8> Header;
	TArray<uint8> Manifest;
	TArray<uint8> Index;
};

struct FEntry
{
	FString Path;
	FString Digest;
	uint64 Offset = 0;
	uint64 Size = 0;
};

class FSha256
{
public:
	FSha256()
	{
		bValid = SHA256_Init(&Context) == 1;
	}

	bool Update(const uint8* Data, uint64 Size)
	{
		bValid = bValid && SHA256_Update(&Context, Data, static_cast<SIZE_T>(Size)) == 1;
		return bValid;
	}

	FString Finish()
	{
		uint8 Digest[SHA256_DIGEST_LENGTH];
		return bValid && SHA256_Final(Digest, &Context) == 1 ? BytesToHex(Digest, sizeof(Digest)).ToLower() : FString();
	}

private:
	SHA256_CTX Context;
	bool bValid = false;
};

bool IsAsciiLetter(TCHAR Value)
{
	return (Value >= 'A' && Value <= 'Z') || (Value >= 'a' && Value <= 'z');
}

bool IsAsciiDigit(TCHAR Value)
{
	return Value >= '0' && Value <= '9';
}

bool IsIdentifier(FStringView Value)
{
	return !Value.IsEmpty() && Value.Len() <= 128 && (IsAsciiLetter(Value[0]) || IsAsciiDigit(Value[0])) &&
	       Algo::AllOf(
	           Value, [](TCHAR Char)
	           { return IsAsciiLetter(Char) || IsAsciiDigit(Char) || Char == '_' || Char == '-' || Char == '.'; });
}

bool IsModuleName(FStringView Name)
{
	return !Name.IsEmpty() && Name.Len() <= 64 && IsAsciiLetter(Name[0]) &&
	       Algo::AllOf(Name, [](TCHAR Char) { return IsAsciiLetter(Char) || IsAsciiDigit(Char) || Char == '_'; });
}

bool IsDigest(FStringView Value)
{
	return Value.Len() == SHA256_DIGEST_LENGTH * 2 &&
	       Algo::AllOf(Value, [](TCHAR Char)
	                   { return IsAsciiDigit(Char) || (Char >= 'a' && Char <= 'f') || (Char >= 'A' && Char <= 'F'); });
}

bool IsVersion(const FString& Value)
{
	TArray<FString> Parts;
	if (Value.Len() > 64 || Value.ParseIntoArray(Parts, TEXT("."), false) != 3)
	{
		return false;
	}
	return Algo::AllOf(Parts,
	                   [](const FString& Part) {
		                   return !Part.IsEmpty() && (Part.Len() == 1 || Part[0] != '0') &&
		                          Algo::AllOf(FStringView(Part), IsAsciiDigit);
	                   });
}

bool HasText(const FJsonObject& Object, const TCHAR* Key, FStringView Expected)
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

bool ReadBytes(IFileHandle& File, uint64 Offset, uint64 Size, TArray<uint8>& OutBytes)
{
	OutBytes.SetNumUninitialized(static_cast<int32>(Size));
	return File.Seek(Offset) && File.Read(OutBytes.GetData(), Size);
}

bool ReadArchiveSections(IFileHandle& Archive, int64 ArchiveSize, FArchiveSections& Sections)
{
	if (ArchiveSize < static_cast<int64>(HeaderSize) || !ReadBytes(Archive, 0, HeaderSize, Sections.Header) ||
	    !DecodeHeader(Sections.Header, ArchiveSize, Sections.Layout))
	{
		return false;
	}
	const auto& Layout = Sections.Layout;
	return ReadBytes(Archive, HeaderSize, Layout.ManifestSize, Sections.Manifest) &&
	       ReadBytes(Archive, Layout.IndexOffset, Layout.IndexSize, Sections.Index);
}

// A JSON object normally overwrites repeated keys. Reject ambiguity before materializing the object.
bool ReadUniqueObject(const FString& Text, TSharedPtr<FJsonObject>& OutObject)
{
	auto Reader = TJsonReaderFactory<>::Create(Text);
	TArray<TSet<FString>> Fields;
	EJsonNotation Notation;
	while (Reader->ReadNext(Notation))
	{
		if (Notation == EJsonNotation::Error)
		{
			return false;
		}
		if (Notation == EJsonNotation::ObjectEnd || Notation == EJsonNotation::ArrayEnd)
		{
			if (Fields.IsEmpty())
			{
				return false;
			}
			Fields.Pop(EAllowShrinking::No);
			continue;
		}
		const FString Key(Reader->GetIdentifier());
		if (!Key.IsEmpty())
		{
			if (Fields.IsEmpty() || Fields.Last().Contains(Key))
			{
				return false;
			}
			Fields.Last().Add(Key);
		}
		if (Notation == EJsonNotation::ObjectStart || Notation == EJsonNotation::ArrayStart)
		{
			if (Fields.Num() >= 32)
			{
				return false;
			}
			Fields.AddDefaulted();
		}
	}
	return Fields.IsEmpty() && Reader->GetErrorMessage().IsEmpty() &&
	       FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), OutObject) && OutObject.IsValid();
}

bool ReadObject(TConstArrayView<uint8> Bytes, TSharedPtr<FJsonObject>& OutObject)
{
	if (Bytes.IsEmpty() || Bytes.Contains(0))
	{
		return false;
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FTCHARToUTF8 RoundTrip(Text.Get(), Text.Length());
	return RoundTrip.Length() == Bytes.Num() && FMemory::Memcmp(RoundTrip.Get(), Bytes.GetData(), Bytes.Num()) == 0 &&
	       ReadUniqueObject(FString(Text.Length(), Text.Get()), OutObject);
}

bool ReadSize(const FJsonObject& Object, const TCHAR* Key, uint64& OutSize)
{
	double Number = 0;
	if (!Object.TryGetNumberField(Key, Number) || !FMath::IsFinite(Number) || Number < 0 ||
	    Number > static_cast<double>(MaxArchiveSize))
	{
		return false;
	}
	OutSize = static_cast<uint64>(Number);
	return static_cast<double>(OutSize) == Number;
}

bool Transfer(IFileHandle& Input, uint64 Size, FSha256& Hash, FPreparationBudget Budget, IFileHandle* Output = nullptr,
              FSha256* ArchiveHash = nullptr)
{
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(static_cast<int32>(FMath::Min<uint64>(Size, 1024 * 1024)));
	while (Size > 0)
	{
		const int64 Count = static_cast<int64>(FMath::Min<uint64>(Size, Buffer.Num()));
		if (Budget.IsExpired() || !Input.Read(Buffer.GetData(), Count) || !Hash.Update(Buffer.GetData(), Count) ||
		    (ArchiveHash && !ArchiveHash->Update(Buffer.GetData(), Count)) ||
		    (Output && !Output->Write(Buffer.GetData(), Count)))
		{
			return false;
		}
		Size -= Count;
	}
	return true;
}

bool FailTransfer(FLoadResult& Result, FPreparationBudget Budget, ELoadError Error, FString Detail)
{
	return Budget.IsExpired() ? Fail(Result, ELoadError::TimedOut, TEXT("Mod package preparation timed out."))
	                          : Fail(Result, Error, MoveTemp(Detail));
}

// ReadPrograms validated the exact field types and bounds. Copy strings out of the temporary JSON tree.
void CopyImplementations(const FJsonObject& Manifest, FMountedPackage& Package)
{
	for (const auto& Value : Manifest.GetArrayField(TEXT("implementations")))
	{
		const auto& Item = Value->AsObject();
		FModImplementation& Implementation = Package.Implementations.AddDefaulted_GetRef();
		Implementation.ClassId = Item->GetStringField(TEXT("classId"));
		Implementation.ParentTypeId = Item->GetStringField(TEXT("parentTypeId"));
		Implementation.Scope = Item->GetStringField(TEXT("scope"));
		Implementation.ExecutorKind = Item->GetStringField(TEXT("executorKind"));
		Implementation.Entry = Item->GetStringField(TEXT("entry"));
		for (const auto& Callback : Item->GetArrayField(TEXT("callbacks")))
		{
			const auto& Fields = Callback->AsObject();
			Implementation.Callbacks.Add({Fields->GetStringField(TEXT("operationId")),
			                              Fields->GetStringField(TEXT("signatureId")),
			                              Fields->GetStringField(TEXT("stage"))});
		}
	}
}

bool ReadFileBytes(IPlatformFile& Files, const FString& Path, int64 Limit, TArray<uint8>& Bytes)
{
	TUniquePtr<IFileHandle> File(Files.OpenRead(*Path));
	return File && File->Size() > 0 && File->Size() <= Limit && ReadBytes(*File, 0, File->Size(), Bytes);
}

bool CheckGameRelease(const FJsonObject& Release)
{
	FString Version, SDKVersion, ProjectId, Registry;
	return IsSchema(Release, TEXT("UMF.GameRelease"), 0) && ReadToken(Release, TEXT("gameProjectId"), ProjectId) &&
	       ReadToken(Release, TEXT("baseReleaseVersion"), Version) && IsIdentifier(Version) &&
	       ReadToken(Release, TEXT("sdkVersion"), SDKVersion) &&
	       (!Release.HasField(TEXT("baseRegistrySha256")) ||
	        (ReadToken(Release, TEXT("baseRegistrySha256"), Registry) && IsDigest(Registry)));
}

bool CheckRelease(const FJsonObject& Release, const FModCookTarget& Target)
{
	FString EngineBuild, Team;
	if (!CheckGameRelease(Release) || !ReadToken(Release, TEXT("engineVersion"), EngineBuild) ||
	    !Release.HasTypedField<EJson::String>(TEXT("macTeamId")) ||
	    !Release.TryGetStringField(TEXT("macTeamId"), Team) ||
	    (!Team.IsEmpty() &&
	     (FCString::Strcmp(Target.Platform, TEXT("Mac")) != 0 || Team.Len() != 10 ||
	      !Algo::AllOf(Team, [](TCHAR Ch) { return IsAsciiDigit(Ch) || (Ch >= 'A' && Ch <= 'Z'); }))))
	{
		return false;
	}
	// UE appends the changelist and branch after the patch version in published releases.
	const FString EngineVersion = FEngineVersion::Current().ToString(EVersionComponent::Patch);
	return HasText(Release, TEXT("targetPlatform"), Target.Platform) &&
	       HasText(Release, TEXT("targetArchitecture"), Target.Architecture) &&
	       HasText(Release, TEXT("cookPlatform"), Target.CookPlatform) &&
	       (HasText(Release, TEXT("backend"), TEXT("Pak")) || HasText(Release, TEXT("backend"), TEXT("IoStore"))) &&
	       (HasText(Release, TEXT("cookConfiguration"), TEXT("Shipping")) ||
	        HasText(Release, TEXT("cookConfiguration"), TEXT("Development"))) &&
	       (EngineBuild == EngineVersion ||
	        EngineBuild.StartsWith(EngineVersion + TEXT("-"), ESearchCase::CaseSensitive));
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

TSharedRef<FJsonObject> MakeIndependentHostRelease(const FModCookTarget* Target)
{
	const auto Release = MakeShared<FJsonObject>();
	Release->SetStringField(TEXT("format"), TEXT("UMF.GameRelease"));
	Release->SetNumberField(TEXT("schemaVersion"), 0);
	Release->SetStringField(TEXT("gameProjectId"), InstalledProjectId());
	Release->SetStringField(TEXT("baseReleaseVersion"), InstalledProjectVersion());
	Release->SetStringField(TEXT("sdkVersion"), TEXT(UMF_AUTHOR_SDK_VERSION));
	if (!Target)
	{
		return Release;
	}
	bool bIoStore = true;
	if (GConfig)
	{
		GConfig->GetBool(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bUseIoStore"), bIoStore, GGameIni);
	}
	Release->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString());
	Release->SetStringField(TEXT("targetPlatform"), Target->Platform);
	Release->SetStringField(TEXT("targetArchitecture"), Target->Architecture);
	Release->SetStringField(TEXT("cookPlatform"), Target->CookPlatform);
	Release->SetStringField(TEXT("cookConfiguration"), UE_BUILD_SHIPPING ? TEXT("Shipping") : TEXT("Development"));
	Release->SetStringField(TEXT("backend"), bIoStore ? TEXT("IoStore") : TEXT("Pak"));
	Release->SetStringField(TEXT("macTeamId"), TEXT(""));
	return Release;
}

bool MatchesReleaseVersions(const FJsonObject& Host, const FJsonObject& Game, FLoadResult& Result)
{
	const FString ProjectId = InstalledProjectId();
	if (!HasText(Host, TEXT("gameProjectId"), ProjectId) || !HasText(Game, TEXT("gameProjectId"), ProjectId))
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

// Installed mods and the extraction cache must be writable by the application.
FString StorageDirectory(bool bCache)
{
#if PLATFORM_IOS || PLATFORM_ANDROID
	return FPaths::ProjectSavedDir();
#else
#if PLATFORM_MAC
	if (FPlatformProperties::RequiresCookedData())
	{
		return FPaths::Combine(FPlatformProcess::UserSettingsDir(), FApp::GetProjectName());
	}
#endif
	if (bCache)
	{
		return FPaths::ProjectSavedDir();
	}
	return FPlatformProperties::RequiresCookedData()
	           ? FPaths::GetPath(FPlatformProcess::ExecutablePath())
	           : FPaths::Combine(FPaths::ProjectDir(), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory());
#endif
}

// A null target requests only the game identity and compatibility policy shared by all platforms.
bool ReadHostRelease(const FModCookTarget* Target, TSharedPtr<FJsonObject>& Out)
{
#if PLATFORM_IOS || PLATFORM_ANDROID
	// Read game data through UE so the release can be staged as an application resource.
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	const FString Directory = FPaths::ProjectContentDir();
#else
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	FString Directory = FPlatformProperties::RequiresCookedData()
	                        ? FPaths::GetPath(FPlatformProcess::ExecutablePath())
	                        : FPaths::ProjectDir() / TEXT("Binaries") / FPlatformProcess::GetBinariesSubdirectory();
#if PLATFORM_MAC
	if (FPlatformProperties::RequiresCookedData() && FPaths::GetCleanFilename(Directory) == TEXT("MacOS"))
	{
		Directory = FPaths::GetPath(Directory) / TEXT("Resources");
	}
#endif
#endif
#if PLATFORM_IOS
	const FString File = Directory / TEXT("modruntimerelease.json");
#else
	const FString File = Directory / TEXT("ModRuntimeRelease.json");
#endif
	TArray<uint8> Bytes;
	if (!Files.FileExists(*File))
	{
		Out = MakeIndependentHostRelease(Target);
	}
	else if (!ReadFileBytes(Files, File, 64 * 1024, Bytes) || !ReadObject(Bytes, Out))
	{
		return false;
	}
	if (!Target)
	{
		return CheckGameRelease(*Out);
	}
	return CheckRelease(*Out, *Target) &&
	       (!FPlatformProperties::RequiresCookedData() ||
	        HasText(*Out, TEXT("cookConfiguration"), UE_BUILD_SHIPPING ? TEXT("Shipping") : TEXT("Development")));
}

bool ReadManifest(const FJsonObject& Manifest, FLoadResult& Result, FString& Plugin, bool& bWasm, bool& bContent,
                  const TSharedPtr<FJsonObject>*& Game)
{
	FMountedPackage& Package = Result.Package;
	Package.Extensions.bDeclared = Manifest.HasField(TEXT("extensions"));
	FString SourceDigest;
	if (!IsSchema(Manifest, TEXT("UMF.ModPackage"), WireVersion) || !ReadGameIdentity(Manifest, Game) ||
	    !IsIdentifier((*Game)->GetStringField(TEXT("baseReleaseVersion"))) ||
	    !ReadToken(Manifest, TEXT("name"), Package.DisplayName) || !IsModuleName(Package.DisplayName) ||
	    !ReadToken(Manifest, TEXT("guid"), Package.ModId) || !ParseModGuid(Package.ModId, Package.Guid) ||
	    !Package.ModId.Equals(Package.Guid.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) ||
	    !ReadToken(Manifest, TEXT("version"), Package.Version) || !IsVersion(Package.Version) ||
	    !ReadToken(Manifest, TEXT("packageRoot"), Package.PackageRoot) ||
	    !Package.PackageRoot.Equals(TEXT("/Mod_") + Package.ModId + TEXT("/"), ESearchCase::CaseSensitive) ||
	    !ReadToken(Manifest, TEXT("sourceSha256"), SourceDigest) || !IsDigest(SourceDigest) ||
	    !ReadPrograms(Manifest, bWasm, bContent) ||
	    Manifest.Values.Num() != 9 + int32(Package.Extensions.bDeclared) + int32(bWasm) + int32(bContent))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Invalid Mod identity, implementations or callbacks."));
	}
	Plugin = TEXT("Mod_") + Package.ModId;
	if (bWasm)
	{
		const auto& Program = *Manifest.GetObjectField(TEXT("wasmProgram"));
		// ReadPrograms has checked the shape and integer range. ModWASM owns the supported ABI.
		Package.WasmAbiVersion = static_cast<uint32>(Program.GetNumberField(TEXT("abiVersion")));
		Package.WasmImportModule = Program.GetStringField(TEXT("module"));
	}
	if (Package.Extensions.bDeclared && !ReadExtensions(Manifest, Result))
	{
		return false;
	}
	CopyImplementations(Manifest, Package);
	for (const FModImplementation& Implementation : Package.Implementations)
	{
		for (const FModCallbackDesc& Callback : Implementation.Callbacks)
		{
			if (!Callback.OperationId.StartsWith(TEXT("hook/")) && !Callback.OperationId.StartsWith(TEXT("event/")))
			{
				// Scope-specific lifecycle callbacks have no package channel. The host resolves their identity.
				continue;
			}
			const bool bDeclared = Package.Extensions.Contracts.ContainsByPredicate(
			    [&Callback](const FExtensionDependency& Contract)
			    {
				    return Callback.OperationId.Equals(Contract.Id.ToString(), ESearchCase::IgnoreCase) &&
				           Callback.SignatureId.Equals(Contract.Signature, ESearchCase::CaseSensitive);
			    });
			if (!bDeclared)
			{
				return Fail(Result, ELoadError::InvalidArchive,
				            TEXT("Undeclared automatic channel: ") + Callback.OperationId);
			}
		}
	}
	return true;
}

// A mixed package is usable only as a whole. Reject a foreign target before reading its program.
bool MatchCookTarget(const FJsonObject& Target, const FModCookTarget& Host, const FJsonObject& Release,
                     FPreparedPackage& Package, FLoadResult& Result)
{
	FString Platform, Architecture, Cook, Engine, Backend;
	if (Target.Values.Num() != 5 || !ReadToken(Target, TEXT("platform"), Platform) ||
	    !ReadToken(Target, TEXT("architecture"), Architecture) || !ReadToken(Target, TEXT("cookPlatform"), Cook) ||
	    !ReadToken(Target, TEXT("engineVersion"), Engine) || !ReadToken(Target, TEXT("backend"), Backend) ||
	    !(Backend.Equals(TEXT("Pak"), ESearchCase::CaseSensitive) ||
	      Backend.Equals(TEXT("IoStore"), ESearchCase::CaseSensitive)))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Malformed Mod cook target."));
	}
	if (!Platform.Equals(Host.Platform, ESearchCase::CaseSensitive) ||
	    !Architecture.Equals(Host.Architecture, ESearchCase::CaseSensitive) ||
	    !Cook.Equals(Host.CookPlatform, ESearchCase::CaseSensitive))
	{
		return Fail(Result, ELoadError::Incompatible,
		            FString::Printf(TEXT("Mod assets require %s/%s (%s). This game uses %s/%s (%s)."), *Platform,
		                            *Architecture, *Cook, Host.Platform, Host.Architecture, Host.CookPlatform));
	}
	if (Engine != FEngineVersion::Current().ToString(EVersionComponent::Patch) ||
	    !HasText(Release, TEXT("backend"), Backend))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Mod assets require a different UE version or backend."));
	}
	Package.Backend = Backend == TEXT("Pak") ? EBackend::Pak : EBackend::IoStore;
	return true;
}

bool ReadEntry(const FJsonObject& Object, uint64 Limit, uint64& Offset, FEntry& Entry)
{
	if (Object.Values.Num() != 3 || !ReadToken(Object, TEXT("path"), Entry.Path) || !IsSafeRelativePath(Entry.Path) ||
	    !ReadToken(Object, TEXT("sha256"), Entry.Digest) || !IsDigest(Entry.Digest) ||
	    !Object.HasTypedField<EJson::Number>(TEXT("size")) || !ReadSize(Object, TEXT("size"), Entry.Size) ||
	    !Entry.Size || Offset > Limit || Entry.Size > Limit - Offset)
	{
		return false;
	}
	Entry.Offset = Offset;
	Offset += Entry.Size;
	return true;
}

bool ReadIndex(const FJsonObject& Index, uint64 Limit, uint64& Offset, FLoadResult& Result, TArray<FEntry>& Entries,
               FPreparedPackage& OutPackage)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Index.TryGetArrayField(TEXT("entries"), Values) || Values->IsEmpty() || Values->Num() > MaxEntries)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("A target payload index has an invalid entry count."));
	}
	OutPackage.ContentRelativePath = ModContentRoot(Result.Package.DisplayName, OutPackage.PluginName);
	TSet<FString> Paths;
	TSet<FString> FoldedPaths;
	FString PreviousPath;
	int32 TocCount = 0;
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FEntry Entry;
		if (!Value || !Value->TryGetObject(Object) || !*Object || !ReadEntry(**Object, Limit, Offset, Entry) ||
		    (!PreviousPath.IsEmpty() && PreviousPath.Compare(Entry.Path, ESearchCase::CaseSensitive) >= 0) ||
		    FoldedPaths.Contains(Entry.Path.ToLower()))
		{
			return Fail(Result, ELoadError::InvalidArchive,
			            TEXT("The index contains an invalid path or payload range."));
		}
		PreviousPath = Entry.Path;
		Paths.Add(Entry.Path);
		FoldedPaths.Add(Entry.Path.ToLower());
		if (!Entry.Path.Equals(TEXT("Content/") + FPaths::GetCleanFilename(Entry.Path), ESearchCase::CaseSensitive))
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Expected a container directly under Content/."));
		}
		const FString Extension = FPaths::GetExtension(Entry.Path);
		if (Extension != TEXT("pak") && Extension != TEXT("utoc") && Extension != TEXT("ucas") &&
		    Extension != TEXT("sig"))
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Unexpected loose file in a cooked target."));
		}
		if (Extension == TEXT("pak"))
		{
			OutPackage.Containers.Add({Entry.Path, {}});
		}
		if (Extension == TEXT("utoc"))
		{
			++TocCount;
		}
		if ((Extension == TEXT("utoc") || Extension == TEXT("ucas")) && OutPackage.Backend == EBackend::Pak)
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("A Pak package contains IoStore payloads."));
		}
		Entries.Add(MoveTemp(Entry));
	}
	if (OutPackage.Containers.IsEmpty() || OutPackage.Containers.Num() > MaxContainers)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The cooked container set is invalid."));
	}
	for (const FString& Path : Paths)
	{
		const FString Extension = FPaths::GetExtension(Path);
		if ((Extension == TEXT("sig") && !Paths.Contains(FPaths::ChangeExtension(Path, TEXT("pak")))) ||
		    (Extension == TEXT("ucas") && !Paths.Contains(FPaths::ChangeExtension(Path, TEXT("utoc")))))
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Unpaired container payload."));
		}
	}
	int32 PairedCount = 0;
	for (FNativeContainer& Container : OutPackage.Containers)
	{
		const FString Toc = FPaths::ChangeExtension(Container.PakPath, TEXT("utoc"));
		if (Paths.Contains(Toc))
		{
			if (!Paths.Contains(FPaths::ChangeExtension(Toc, TEXT("ucas"))))
			{
				return Fail(Result, ELoadError::InvalidArchive, TEXT("An IoStore table is missing its data payload."));
			}
			Container.TocPath = Toc;
			++PairedCount;
		}
	}
	if (PairedCount != TocCount || (OutPackage.Backend == EBackend::IoStore && PairedCount == 0))
	{
		return Fail(Result, ELoadError::InvalidArchive,
		            TEXT("The IoStore and Pak payloads do not form container pairs."));
	}
	return true;
}

void ResolvePaths(const FString& Root, FPreparedPackage& Package)
{
	Package.StageRoot = Root / TEXT("Content");
	for (FNativeContainer& Container : Package.Containers)
	{
		Container.PakPath = Root / Container.PakPath;
		if (!Container.TocPath.IsEmpty())
		{
			Container.TocPath = Root / Container.TocPath;
		}
	}
}

bool IsLink(IPlatformFile& Files, const FString& Path)
{
	return Files.IsSymlink(*Path) == ESymlinkResult::Symlink;
}

bool VerifyCache(IPlatformFile& Files, const FString& Directory, const TArray<FEntry>& Entries,
                 FPreparationBudget Budget)
{
	if (IsLink(Files, Directory))
	{
		return false;
	}
	TSet<FString> Expected;
	for (const FEntry& Entry : Entries)
	{
		Expected.Add(FPaths::Combine(Directory, Entry.Path));
	}
	int32 Visited = 0;
	if (!Files.IterateDirectoryRecursively(*Directory,
	                                       [&Files, &Expected, &Visited, Budget](const TCHAR* Path, bool bIsDirectory)
	                                       {
		                                       FString Normalized(Path);
		                                       FPaths::NormalizeFilename(Normalized);
		                                       return !Budget.IsExpired() && ++Visited <= MaxEntries * 16 &&
		                                              !IsLink(Files, Normalized) &&
		                                              (bIsDirectory || Expected.Remove(Normalized) == 1);
	                                       }) ||
	    !Expected.IsEmpty())
	{
		return false;
	}
	for (const FEntry& Entry : Entries)
	{
		const FString Path = FPaths::Combine(Directory, Entry.Path);
		TUniquePtr<IFileHandle> File(Files.OpenRead(*Path));
		FSha256 Hash;
		if (!File || File->Size() != static_cast<int64>(Entry.Size) || !Transfer(*File, Entry.Size, Hash, Budget) ||
		    !Hash.Finish().Equals(Entry.Digest, ESearchCase::IgnoreCase))
		{
			return false;
		}
	}
	return true;
}

bool PrepareCache(IFileHandle& Input, const TArray<FEntry>& Entries, const FModCookTarget& Target,
                  FPreparationBudget Budget, FLoadResult& Result, FString& OutCacheDirectory)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(StorageDirectory(true), TEXT("ModCache")));
	if (!Files.CreateDirectoryTree(*Root) || !Files.DirectoryExists(*Root) || IsLink(Files, Root))
	{
		return Fail(Result, ELoadError::CacheFailure, TEXT("The mod cache root could not be prepared."));
	}
	OutCacheDirectory = Root / (Result.Package.ArchiveSha256 + TEXT("-") + HostArchitecture() + TEXT("-") +
	                            ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName()));
	if (Files.DirectoryExists(*OutCacheDirectory))
	{
		return VerifyCache(Files, OutCacheDirectory, Entries, Budget) ||
		       FailTransfer(Result, Budget, ELoadError::CacheFailure,
		                    TEXT("The existing mod cache differs from the verified archive."));
	}
	const FString Pending = FPaths::Combine(Root, TEXT(".pending-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (Files.DirectoryExists(*Pending) || IsLink(Files, Pending) || !Files.CreateDirectory(*Pending))
	{
		return Fail(Result, ELoadError::CacheFailure, TEXT("The temporary mod cache could not be created."));
	}
	ON_SCOPE_EXIT
	{
		// OWNERSHIP: Clean up the unpublished directory owned by this call.
		if (Files.DirectoryExists(*Pending) && !IsLink(Files, Pending))
		{
			Files.DeleteDirectoryRecursively(*Pending);
		}
	};
	for (const FEntry& Entry : Entries)
	{
		const FString Path = FPaths::Combine(Pending, Entry.Path);
		if (!Files.CreateDirectoryTree(*FPaths::GetPath(Path)) || !Input.Seek(Entry.Offset))
		{
			return Fail(Result, ELoadError::CacheFailure, TEXT("A payload path could not be prepared."));
		}
		TUniquePtr<IFileHandle> Output(Files.OpenWrite(*Path, false, false));
		FSha256 Hash;
		if (!Output || !Transfer(Input, Entry.Size, Hash, Budget, Output.Get()) || !Output->Flush())
		{
			return FailTransfer(Result, Budget, ELoadError::CacheFailure, TEXT("A payload could not be extracted."));
		}
		if (!Hash.Finish().Equals(Entry.Digest, ESearchCase::IgnoreCase))
		{
			return Fail(Result, ELoadError::IntegrityFailure,
			            FString::Printf(TEXT("Invalid payload for %s/%s: %s"), Target.Platform, Target.Architecture,
			                            *Entry.Path));
		}
	}
	// INVARIANT: Publish only after every payload verifies. If another
	// preparation wins the cache path, verify its contents before reuse.
#if PLATFORM_IOS
	// UE's iOS MoveFile locates its source with FileExists, which excludes directories.
	// Resolve both siblings in the same writable container before renaming the directory.
	const FString Source = Files.ConvertToAbsolutePathForExternalAppForWrite(*Pending);
	const FString Destination = Files.ConvertToAbsolutePathForExternalAppForWrite(*OutCacheDirectory);
	const bool bPublished = !Source.IsEmpty() && !Destination.IsEmpty() &&
	                        FPaths::GetPath(Source).Equals(FPaths::GetPath(Destination), ESearchCase::CaseSensitive) &&
	                        std::rename(TCHAR_TO_UTF8(*Source), TCHAR_TO_UTF8(*Destination)) == 0;
#else
	const bool bPublished = Files.MoveFile(*OutCacheDirectory, *Pending);
#endif
	if (!bPublished && !VerifyCache(Files, OutCacheDirectory, Entries, Budget))
	{
		return FailTransfer(Result, Budget, ELoadError::CacheFailure,
		                    TEXT("The verified cache directory could not be committed."));
	}
	return true;
}

// The shared program never enters the filesystem cache. Check and retain the same bounded snapshot.
bool ReadWasm(IFileHandle& Archive, const FJsonObject& Index, uint64 Limit, uint64& Offset, FSha256& ArchiveHash,
              FPreparationBudget Budget, FLoadResult& Result, TArray<uint8>& Bytes)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	FEntry Entry;
	if (!Index.TryGetObjectField(TEXT("wasm"), Object) || !*Object || !ReadEntry(**Object, Limit, Offset, Entry) ||
	    !Entry.Path.Equals(WasmPath, ESearchCase::CaseSensitive) || Entry.Size > MaxWasmSize)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Missing or malformed shared WASM entry."));
	}
	FSha256 Digest;
	if (Budget.IsExpired() || !ReadBytes(Archive, Entry.Offset, Entry.Size, Bytes) ||
	    !Digest.Update(Bytes.GetData(), Bytes.Num()) ||
	    !Digest.Finish().Equals(Entry.Digest, ESearchCase::IgnoreCase) ||
	    !ArchiveHash.Update(Bytes.GetData(), Bytes.Num()))
	{
		return FailTransfer(Result, Budget, ELoadError::IntegrityFailure, TEXT("Shared WASM payload digest mismatch."));
	}
	if (!IsWasm(Bytes))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Expected a standard WASM module at Code/Main.wasm."));
	}
	return true;
}

bool ShouldEnforcePackageAllowlist(const FLoadPolicy& Policy)
{
	return Policy.bEnforcePackageAllowlist.Get(!Policy.TrustedPackageSha256.IsEmpty());
}
} // namespace

bool Fail(FLoadResult& Result, ELoadError Error, FString Detail)
{
	Result.Error = Error;
	Result.Detail = MoveTemp(Detail);
	return false;
}

bool ValidatePolicy(const FLoadPolicy& Policy, FLoadResult& Result)
{
	if (!FMath::IsFinite(Policy.PreparationTimeoutSeconds) || Policy.PreparationTimeoutSeconds < 1.0 ||
	    Policy.PreparationTimeoutSeconds > 3600.0)
	{
		return Fail(Result, ELoadError::InvalidPolicy,
		            TEXT("The preparation timeout must be between 1 and 3600 seconds."));
	}
	if (Policy.Selection.Archives.Num() > 128 || (Policy.Selection.Enabled && Policy.Selection.Enabled->Num() > 128) ||
	    Policy.Selection.Required.Num() > 128 || Policy.Selection.PreferredOrder.Num() > 128)
	{
		return Fail(Result, ELoadError::InvalidPolicy, TEXT("The package selection exceeds the configured limit."));
	}
	for (const auto& [Id, Digest] : Policy.Selection.Archives)
	{
		FGuid Guid;
		if (!ParseModGuid(Id, Guid) ||
		    !Id.Equals(Guid.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) ||
		    (!IsDigest(Digest) && !IsVersion(Digest)))
		{
			return Fail(Result, ELoadError::InvalidPolicy,
			            TEXT("A package pin has an invalid Mod ID, version or digest."));
		}
	}
	if (Policy.GameplayReleases.Num() > MaxTrustedDigests)
	{
		return Fail(Result, ELoadError::InvalidPolicy, TEXT("The gameplay release catalog is too large."));
	}
	for (const auto& [Digest, Release] : Policy.GameplayReleases)
	{
		if (Digest != Digest.ToLower() || !IsDigest(Digest) || !IsIdentifier(Release.ReleaseId) ||
		    !IsDigest(Release.CompatibilityDigest))
		{
			return Fail(Result, ELoadError::InvalidPolicy, TEXT("The gameplay release catalog has an invalid entry."));
		}
	}
	if (ShouldEnforcePackageAllowlist(Policy) &&
	    (Policy.TrustedPackageSha256.Num() > MaxTrustedDigests ||
	     !Algo::AllOf(Policy.TrustedPackageSha256, [](const FString& Value) { return IsDigest(Value); })))
	{
		return Fail(Result, ELoadError::InvalidPolicy,
		            TEXT("TrustedPackageSha256 exceeds the digest limit or contains an invalid SHA-256."));
	}
	return true;
}

bool IsSafeRelativePath(FStringView Path)
{
	return ValidRelativePath(Path);
}

bool FPreparationBudget::IsExpired() const
{
	return (Cancellation && Cancellation->Load()) || FPlatformTime::Seconds() >= Deadline;
}

bool ReadArchive(FPreparationBudget Budget, FLoadResult& Result, TUniquePtr<IFileHandle> SuppliedArchive,
                 const FLoadPolicy* Policy, FPreparedPackage* OutPackage, const TSet<FString>* MountedIds)
{
	TUniquePtr<IFileHandle> Archive = MoveTemp(SuppliedArchive);
	if (!Archive)
	{
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		if ((!Policy || FPaths::GetExtension(Result.Path).Equals(TEXT("mod"), ESearchCase::IgnoreCase)) &&
		    !IsLink(Files, Result.Path))
		{
			Archive.Reset(Files.OpenRead(*Result.Path));
		}
		if (!Archive)
		{
			return Fail(Result, ELoadError::InputUnavailable, TEXT("A physical .mod archive could not be opened."));
		}
	}
	const int64 FileSize = Archive->Size();
	if (FileSize > static_cast<int64>(MaxArchiveSize))
	{
		return Fail(Result, ELoadError::LimitExceeded, TEXT("The mod archive exceeds 64 GiB."));
	}
	FArchiveSections Sections;
	if (!ReadArchiveSections(*Archive, FileSize, Sections))
	{
		return Fail(Result, ELoadError::InvalidArchive,
		            FString::Printf(TEXT("Expected a complete UMFMOD v%u archive."), static_cast<uint32>(WireVersion)));
	}
	TSharedPtr<FJsonObject> HostRelease;
	FSha256 ArchiveHash;
	ArchiveHash.Update(Sections.Header.GetData(), Sections.Header.Num());
	ArchiveHash.Update(Sections.Manifest.GetData(), Sections.Manifest.Num());

	TSharedPtr<FJsonObject> Manifest;
	TSharedPtr<FJsonObject> PayloadIndex;
	const TSharedPtr<FJsonObject>* Game = nullptr;
	const auto& Layout = Sections.Layout;
	bool bHasWasm = false, bHasContent = false;
	FString PluginName;
	if (!ReadObject(Sections.Manifest, Manifest) || !ReadObject(Sections.Index, PayloadIndex))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Invalid JSON manifest or payload index."));
	}
	if (!ReadManifest(*Manifest, Result, PluginName, bHasWasm, bHasContent, Game))
	{
		return false;
	}
	if (PayloadIndex->Values.Num() != 1 + int32(bHasWasm) + int32(bHasContent) ||
	    PayloadIndex->HasField(TEXT("wasm")) != bHasWasm || PayloadIndex->HasField(TEXT("entries")) != bHasContent)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The payload index and manifest disagree."));
	}
	FSha256 ManifestHash;
	ManifestHash.Update(Sections.Manifest.GetData(), Sections.Manifest.Num());
	const FString ManifestDigest = ManifestHash.Finish();
	if (ManifestDigest.IsEmpty() || !HasText(*PayloadIndex, TEXT("manifestSha256"), ManifestDigest))
	{
		return Fail(Result, ELoadError::IntegrityFailure, TEXT("Mod manifest digest mismatch."));
	}
	// A standalone program has no UE target, cook configuration or container backend.
	const FModCookTarget* HostSpec = bHasContent ? FindHostTarget() : nullptr;
	if ((bHasContent && !HostSpec) || !ReadHostRelease(HostSpec, HostRelease))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Missing or incompatible host game release."));
	}
	FPreparedPackage Prepared;
	Prepared.PluginName = MoveTemp(PluginName);
	if (!MatchesReleaseVersions(*HostRelease, **Game, Result) ||
	    (bHasContent &&
	     !MatchCookTarget(*Manifest->GetObjectField(TEXT("target")), *HostSpec, *HostRelease, Prepared, Result)))
	{
		return false;
	}
	uint64 NextPayloadOffset = HeaderSize + Layout.ManifestSize;
	if (!Archive->Seek(NextPayloadOffset))
	{
		return Fail(Result, ELoadError::IntegrityFailure, TEXT("Cannot read the shared payload."));
	}
	TArray<uint8> WasmCode;
	if (bHasWasm && !ReadWasm(*Archive, *PayloadIndex, Layout.IndexOffset, NextPayloadOffset, ArchiveHash, Budget,
	                          Result, WasmCode))
	{
		return false;
	}
	TArray<FEntry> Entries;
	if (bHasContent && !ReadIndex(*PayloadIndex, Layout.IndexOffset, NextPayloadOffset, Result, Entries, Prepared))
	{
		return false;
	}
	if (Entries.Num() + int32(bHasWasm) > MaxEntries)
	{
		return Fail(Result, ELoadError::LimitExceeded, TEXT("Too many package entries."));
	}
	if (NextPayloadOffset != Layout.IndexOffset)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The index does not cover all payload bytes."));
	}
	for (const FEntry& Entry : Entries)
	{
		FSha256 Hash;
		if (!Transfer(*Archive, Entry.Size, Hash, Budget, nullptr, &ArchiveHash) ||
		    !Hash.Finish().Equals(Entry.Digest, ESearchCase::IgnoreCase))
		{
			return FailTransfer(Result, Budget, ELoadError::IntegrityFailure,
			                    TEXT("Invalid cooked entry digest: ") + Entry.Path);
		}
	}
	ArchiveHash.Update(Sections.Index.GetData(), Sections.Index.Num());
	FString& ArchiveDigest = Result.Package.ArchiveSha256;
	ArchiveDigest = ArchiveHash.Finish();
	if (ArchiveDigest.IsEmpty())
	{
		return Fail(Result, ELoadError::IntegrityFailure, TEXT("Could not compute the Mod archive digest."));
	}
	// Inventory inspection stops before admission, cache writes, mounting or executor startup.
	if (!Policy)
	{
		return true;
	}
	check(OutPackage);
	const bool bApproved = Policy->TrustedPackageSha256.ContainsByPredicate(
	    [&ArchiveDigest](const FString& Trusted) { return Trusted.Equals(ArchiveDigest, ESearchCase::IgnoreCase); });
	if (ShouldEnforcePackageAllowlist(*Policy) && !bApproved)
	{
		return Fail(Result, ELoadError::Untrusted, TEXT("The package digest was not approved by this host."));
	}
	// Cooked UE packages may execute on load, even when the manifest claims to contain data only.
	// The loader cannot prove their imports safe from self-reported metadata. Require host-approved
	// bytes before handing any container to UE. Pure WASM uses the ordinary archive policy above.
	const FString* Pin = Policy->Selection.Archives.Find(Result.Package.ModId);
	if (bHasContent && !bApproved && (!Pin || !Pin->Equals(ArchiveDigest, ESearchCase::IgnoreCase)))
	{
		return Fail(Result, ELoadError::Untrusted,
		            TEXT("Cooked UE content requires an approved package digest or an exact host archive pin."));
	}
	if (MountedIds && MountedIds->Contains(Result.Package.ModId))
	{
		OutPackage->bSkipped = true;
		return true;
	}
	if (bHasContent)
	{
		FString CacheDirectory;
		if (!PrepareCache(*Archive, Entries, *HostSpec, Budget, Result, CacheDirectory))
		{
			return false;
		}
		ResolvePaths(CacheDirectory, Prepared);
	}
	*OutPackage = MoveTemp(Prepared);
	Result.Package.WasmCode = MoveTemp(WasmCode);
	return true;
}
} // namespace Mod::Loader::Private

FString Mod::Loader::Private::InstalledModDirectory()
{
	return FPaths::ConvertRelativePathToFull(StorageDirectory(false) / TEXT("Mods"));
}

bool Mod::Loader::Private::ReadHostBackend(EBackend& OutBackend, FString& Error)
{
	TSharedPtr<FJsonObject> Release;
	const auto* Target = PackageWire::FindHostTarget();
	if (!Target || !ReadHostRelease(Target, Release))
	{
		Error = TEXT("Could not resolve the installed game release for this platform and architecture.");
		return false;
	}
	OutBackend = HasText(*Release, TEXT("backend"), TEXT("Pak")) ? EBackend::Pak : EBackend::IoStore;
	return true;
}

bool Mod::Loader::IModLoaderModule::ReadGameplayRelease(FGameplayRelease& OutRelease)
{
	using namespace Private;
	TSharedPtr<FJsonObject> Release;
	if (!ReadHostRelease(nullptr, Release) || !HasText(*Release, TEXT("gameProjectId"), InstalledProjectId()))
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
		Release->TryGetStringField(TEXT("baseRegistrySha256"), Digest);
	}
	Digest.ToLowerInline();
	if (!IsDigest(Digest))
	{
		return false;
	}
	OutRelease = {Release->GetStringField(TEXT("baseReleaseVersion")), MoveTemp(Digest)};
	return true;
}

FString Mod::Loader::HashPackagePlan(const FString& CanonicalPlan)
{
	const FTCHARToUTF8 Bytes(*CanonicalPlan);
	Private::FSha256 Hash;
	return Hash.Update(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()) ? Hash.Finish() : FString();
}
