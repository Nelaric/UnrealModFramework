// Copyright (c) 2026 Nelaric Contributors
#include "ModPackageArchive.h"

#include "ModNativeTarget.h"
#include "ModNativeImports.h"
#include "ModPackageExtensions.h"
#include "ModPackageMount.h"
#include "ModCookInspection.h"

#include "Algo/AllOf.h"
#include "Algo/Count.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformProperties.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersion.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#define UI OPENSSL_UI
#include <openssl/evp.h>
#undef UI
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace Mod::Loader::Private
{
namespace
{
// Private UMFMOD v5 layout shared with the publisher's aggregate writer.
constexpr uint64 HeaderSize = 64;
constexpr uint64 MaxArchiveSize = 64ull * 1024 * 1024 * 1024;
constexpr uint64 MaxManifestSize = 1024 * 1024;
constexpr uint64 MaxIndexSize = 64 * 1024 * 1024;
constexpr int32 MaxEntries = 65536;
constexpr int32 MaxContainers = 128;
constexpr int32 MaxLifecycleClasses = 64;
constexpr int32 MaxTrustedDigests = 4096;
constexpr int64 MaxNativeExtensionBytes = 64ll * 1024 * 1024;
constexpr uint64 SignatureSize = 64;
constexpr uint8 WireVersion = 5;

struct FTargetSpec
{
	const TCHAR* Platform;
	const TCHAR* Architecture;
	const TCHAR* CookPlatform;
	Native::EImageFormat Image;

	Native::FTarget NativeTarget() const
	{
		return {FCString::Strcmp(Architecture, TEXT("x64")) == 0 ? Native::EArchitecture::X64
		                                                         : Native::EArchitecture::Arm64,
		        Image};
	}
};

constexpr FTargetSpec Targets[] = {
#define MOD_TARGET(Platform, Arch, Cook, Format)                                                                       \
	{TEXT(#Platform), TEXT(#Arch), TEXT(#Cook), Native::EImageFormat::Format},
#include "ModPackageTargets.inl"
#undef MOD_TARGET
};

constexpr TCHAR NativePrefix[] = TEXT("Native/");
constexpr uint8 Magic[] = {'U', 'M', 'F', 'M', 'O', 'D', 0, 0};

enum class EPackageKind : uint64
{
	All = 0,
	MacOS = 1,
	WindowsLinux = 2,
};

struct FArchiveLayout
{
	uint64 ManifestSize = 0;
	uint64 IndexOffset = 0;
	uint64 IndexSize = 0;
};

struct FEntry
{
	FString Path;
	FString Digest;
	uint64 Offset = 0;
	uint64 Size = 0;
};

struct FArchiveContents
{
	FString CookPlatform;
	FString NativeFile;
	FString ProfileId;
	TArray<FEntry> Entries;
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
	return Object.TryGetStringField(Key, Value) && FStringView(Value).Equals(Expected, ESearchCase::CaseSensitive);
}

bool IsSchema(const FJsonObject& Object, const TCHAR* Format, uint8 ExpectedVersion)
{
	double Version = 0;
	return HasText(Object, TEXT("format"), Format) && Object.TryGetNumberField(TEXT("schemaVersion"), Version) &&
	       Version == ExpectedVersion;
}

uint64 ReadUInt64(const uint8* Data)
{
	uint64 Value = 0;
	for (uint32 Index = 0; Index < 8; ++Index)
	{
		Value |= static_cast<uint64>(Data[Index]) << (Index * 8);
	}
	return Value;
}

bool ReadLayout(TConstArrayView<uint8> Header, uint64 FileSize, FArchiveLayout& OutLayout)
{
	const uint8 Version = Header[8];
	const uint64 VersionAndHeaderSize = (HeaderSize << 32) | Version;
	const auto Kind = static_cast<EPackageKind>(ReadUInt64(Header.GetData() + 56));
	if (FMemory::Memcmp(Header.GetData(), Magic, sizeof(Magic)) != 0 || Version != WireVersion ||
	    ReadUInt64(Header.GetData() + 8) != VersionAndHeaderSize || ReadUInt64(Header.GetData() + 16) != HeaderSize ||
	    ReadUInt64(Header.GetData() + 48) != FileSize ||
	    (Kind != EPackageKind::All && Kind != EPackageKind::MacOS && Kind != EPackageKind::WindowsLinux))
	{
		return false;
	}
	OutLayout.ManifestSize = ReadUInt64(Header.GetData() + 24);
	OutLayout.IndexOffset = ReadUInt64(Header.GetData() + 32);
	OutLayout.IndexSize = ReadUInt64(Header.GetData() + 40);
	return OutLayout.ManifestSize > 0 && OutLayout.ManifestSize <= MaxManifestSize && OutLayout.IndexSize > 0 &&
	       OutLayout.IndexSize <= MaxIndexSize && OutLayout.IndexOffset >= HeaderSize + OutLayout.ManifestSize &&
	       OutLayout.IndexOffset <= FileSize && OutLayout.IndexSize + SignatureSize == FileSize - OutLayout.IndexOffset;
}

bool ReadBytes(IFileHandle& File, uint64 Offset, uint64 Size, TArray<uint8>& OutBytes)
{
	OutBytes.SetNumUninitialized(static_cast<int32>(Size));
	return File.Seek(Offset) && File.Read(OutBytes.GetData(), Size);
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
	       FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), OutObject) &&
	       OutObject.IsValid();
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
              FSha256* Whole = nullptr)
{
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(static_cast<int32>(FMath::Min<uint64>(Size, 1024 * 1024)));
	while (Size > 0)
	{
		const int64 Count = static_cast<int64>(FMath::Min<uint64>(Size, Buffer.Num()));
		if (Budget.IsExpired() || !Input.Read(Buffer.GetData(), Count) || !Hash.Update(Buffer.GetData(), Count) ||
		    (Whole && !Whole->Update(Buffer.GetData(), Count)) || (Output && !Output->Write(Buffer.GetData(), Count)))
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

bool ReadLifecycleClasses(const FJsonObject& Manifest, FLoadResult& Result)
{
	const TArray<TSharedPtr<FJsonValue>>* Classes = nullptr;
	if (!Manifest.TryGetArrayField(TEXT("lifecycleClasses"), Classes) || Classes->Num() > MaxLifecycleClasses)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The lifecycle class list is invalid or oversized."));
	}
	FMountedPackage& Package = Result.Package;
	TSet<FString> Seen;
	for (const TSharedPtr<FJsonValue>& Entry : *Classes)
	{
		FString Path, PackageName, ClassName;
		if (!Entry->TryGetString(Path) || Path.Len() > 512 ||
		    !Path.StartsWith(Package.PackageRoot, ESearchCase::CaseSensitive) ||
		    !Path.Split(TEXT("."), &PackageName, &ClassName) ||
		    !FPackageName::IsValidTextForLongPackageName(PackageName) ||
		    !ClassName.Equals(FPackageName::GetShortName(PackageName) + TEXT("_C"), ESearchCase::CaseSensitive) ||
		    Seen.Contains(Path))
		{
			return Fail(Result, ELoadError::InvalidArchive,
			            TEXT("A lifecycle Blueprint class is invalid, duplicated, or outside the mod root."));
		}
		Seen.Add(Path);
		Package.LifecycleClasses.Add(MoveTemp(Path));
	}
	Package.LifecycleClasses.Sort([](const FString& Left, const FString& Right)
	                              { return Left.Compare(Right, ESearchCase::CaseSensitive) < 0; });
	return true;
}

FString HashBytes(TConstArrayView<uint8> Bytes)
{
	FSha256 Hash;
	Hash.Update(Bytes.GetData(), Bytes.Num());
	return Hash.Finish();
}

bool DigestField(const FJsonObject& Json, const TCHAR* Key)
{
	FString Value;
	return Json.TryGetStringField(Key, Value) && IsDigest(Value);
}

bool ReadFileBytes(const FString& Path, int64 Limit, TArray<uint8>& Bytes)
{
	auto& Files = IPlatformFile::GetPlatformPhysical();
	TUniquePtr<IFileHandle> File(Files.OpenRead(*Path));
	return File && File->Size() > 0 && File->Size() <= Limit && ReadBytes(*File, 0, File->Size(), Bytes);
}

bool CheckRelease(const FJsonObject& Release, const FTargetSpec& Target)
{
	FString Version, SdkVersion, Team;
	if (!Release.TryGetStringField(TEXT("sdkVersion"), SdkVersion) || SdkVersion.IsEmpty() ||
	    !Release.TryGetStringField(TEXT("macTeamId"), Team) ||
	    (!Team.IsEmpty() &&
	     (Target.Image != Native::EImageFormat::MachO || Team.Len() != 10 ||
	      !Algo::AllOf(Team, [](TCHAR Ch) { return IsAsciiDigit(Ch) || (Ch >= 'A' && Ch <= 'Z'); }))))
	{
		return false;
	}
	return IsSchema(Release, TEXT("UMF.GameRelease"), 2) && HasText(Release, TEXT("targetPlatform"), Target.Platform) &&
	       HasText(Release, TEXT("targetArchitecture"), Target.Architecture) &&
	       HasText(Release, TEXT("cookPlatform"), Target.CookPlatform) &&
	       (HasText(Release, TEXT("backend"), TEXT("Pak")) || HasText(Release, TEXT("backend"), TEXT("IoStore"))) &&
	       (HasText(Release, TEXT("cookConfiguration"), TEXT("Shipping")) ||
	        HasText(Release, TEXT("cookConfiguration"), TEXT("Development"))) &&
	       Release.TryGetStringField(TEXT("baseReleaseVersion"), Version) && IsIdentifier(Version) &&
	       HasText(Release, TEXT("engineVersion"), FEngineVersion::Current().ToString()) &&
	       DigestField(Release, TEXT("baseRegistrySha256")) && DigestField(Release, TEXT("cookInputsHash")) &&
	       DigestField(Release, TEXT("sdkContractSha256")) && DigestField(Release, TEXT("sdkFingerprint")) &&
	       DigestField(Release, TEXT("contractHash")) && DigestField(Release, TEXT("projectionHash")) &&
	       DigestField(Release, TEXT("nativeABIHash")) && DigestField(Release, TEXT("buildPublicKey"));
}

// Keep writable Mod files outside a signed macOS app bundle.
FString StorageDirectory(bool bCache)
{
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
}

int32 ReadHostRelease(TSharedPtr<FJsonObject>& Out)
{
#if WITH_EDITOR
	const FString Platform = ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName());
#else
	const FString Platform = ANSI_TO_TCHAR(FPlatformProperties::PlatformName());
#endif
	for (int32 I = 0; I < UE_ARRAY_COUNT(Targets); ++I)
	{
		const auto& Target = Targets[I];
		if (!Platform.Equals(Target.CookPlatform, ESearchCase::CaseSensitive) ||
		    FCString::Strcmp(Target.Architecture, Native::GetHostArchitecture()) != 0)
		{
			continue;
		}
		FString Directory = FPlatformProperties::RequiresCookedData()
		                        ? FPaths::GetPath(FPlatformProcess::ExecutablePath())
		                        : FPaths::ProjectDir() / TEXT("Binaries") / Target.Platform;
#if PLATFORM_MAC
		if (FPlatformProperties::RequiresCookedData() && FPaths::GetCleanFilename(Directory) == TEXT("MacOS"))
		{
			Directory = FPaths::GetPath(Directory) / TEXT("Resources");
		}
#endif
		TArray<uint8> Bytes;
		if (!ReadFileBytes(Directory / TEXT("ModRuntimeRelease.json"), 64 * 1024, Bytes) || !ReadObject(Bytes, Out) ||
		    !CheckRelease(*Out, Target))
		{
			return INDEX_NONE;
		}
		if (FPlatformProperties::RequiresCookedData() &&
		    !HasText(*Out, TEXT("cookConfiguration"), UE_BUILD_SHIPPING ? TEXT("Shipping") : TEXT("Development")))
		{
			return INDEX_NONE;
		}
		return I;
	}
	return INDEX_NONE;
}

bool VerifySignature(const FString& KeyHex, const FString& MetadataDigest, TConstArrayView<uint8> Signature)
{
	uint8 Key[32];
	if (!IsDigest(KeyHex) || !IsDigest(MetadataDigest) || HexToBytes(KeyHex, Key) != sizeof(Key))
	{
		return false;
	}
	EVP_PKEY* PublicKey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, Key, sizeof(Key));
	EVP_MD_CTX* Context = EVP_MD_CTX_new();
	const FTCHARToUTF8 Message(*(TEXT("UMFMOD5:") + MetadataDigest));
	const bool bValid = PublicKey && Context &&
	                    EVP_DigestVerifyInit(Context, nullptr, nullptr, nullptr, PublicKey) == 1 &&
	                    EVP_DigestVerify(Context, Signature.GetData(), Signature.Num(),
	                                     reinterpret_cast<const uint8*>(Message.Get()), Message.Length()) == 1;
	EVP_MD_CTX_free(Context);
	EVP_PKEY_free(PublicKey);
	return bValid;
}

bool ReadManifest(const FJsonObject& Manifest, FLoadResult& Result, FString& Plugin, bool& bNative)
{
	FMountedPackage& Package = Result.Package;
	Package.Extensions.bDeclared = Manifest.HasField(TEXT("extensions"));
	if (Manifest.Values.Num() != (Package.Extensions.bDeclared ? 10 : 9) ||
	    !IsSchema(Manifest, TEXT("UMF.ModPackage"), WireVersion) ||
	    !Manifest.TryGetStringField(TEXT("pluginName"), Plugin) || !IsModuleName(Plugin) ||
	    !Manifest.TryGetStringField(TEXT("modId"), Package.ModId) ||
	    !Package.ModId.Equals(Plugin.ToLower(), ESearchCase::CaseSensitive) ||
	    !Manifest.TryGetStringField(TEXT("version"), Package.Version) || !IsVersion(Package.Version) ||
	    !Manifest.TryGetStringField(TEXT("packageRoot"), Package.PackageRoot) ||
	    !Package.PackageRoot.Equals(TEXT("/") + Plugin + TEXT("/"), ESearchCase::CaseSensitive) ||
	    !Manifest.TryGetBoolField(TEXT("native"), bNative) || !DigestField(Manifest, TEXT("sourceSha256")))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Invalid shared Mod identity or source digest."));
	}
	if (!ReadLifecycleClasses(Manifest, Result) || (Package.Extensions.bDeclared && !ReadExtensions(Manifest, Result)))
	{
		return false;
	}
	return !bNative || Package.Extensions.SchemaVersion == 2 ||
	       Fail(Result, ELoadError::InvalidArchive, TEXT("A native extension needs a schema 2 declaration."));
}

int32 FindTarget(const FJsonObject& Release)
{
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Targets); ++Index)
	{
		if (HasText(Release, TEXT("targetPlatform"), Targets[Index].Platform) &&
		    HasText(Release, TEXT("targetArchitecture"), Targets[Index].Architecture))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool ReadProfile(const FJsonObject& Group, const FString& ManifestHash, const TSharedPtr<FJsonObject>& Release,
                 int32 HostIndex, bool bNative, int32& TargetIndex, FArchiveContents& Contents,
                 FPreparedPackage& Package, FLoadResult& Result)
{
	FString Text;
	TSharedPtr<FJsonObject> Profile;
	const TSharedPtr<FJsonObject>* Game = nullptr;
	if (Group.Values.Num() != 3 || !Group.TryGetStringField(TEXT("profile"), Text) || Text.Len() > 128 * 1024 ||
	    !Group.TryGetStringField(TEXT("cookProfileId"), Contents.ProfileId) || !IsDigest(Contents.ProfileId) ||
	    !Contents.ProfileId.Equals(HashPackagePlan(Text), ESearchCase::CaseSensitive) ||
	    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Profile) || !Profile ||
	    Profile->Values.Num() != 2 || !HasText(*Profile, TEXT("manifestSha256"), ManifestHash) ||
	    !Profile->TryGetObjectField(TEXT("release"), Game) || !*Game)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Missing or invalid cook profile."));
	}
	TargetIndex = FindTarget(**Game);
	if (TargetIndex == INDEX_NONE)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The cook profile declares an unsupported target."));
	}
	const FTargetSpec& Spec = Targets[TargetIndex];
	if (!CheckRelease(**Game, Spec))
	{
		return Fail(
		    Result, ELoadError::InvalidArchive,
		    FString::Printf(TEXT("Missing or invalid cook profile for %s/%s."), Spec.Platform, Spec.Architecture));
	}
	for (const TCHAR* Key :
	     {TEXT("baseReleaseVersion"), TEXT("sdkVersion"), TEXT("contractHash"), TEXT("projectionHash"),
	      TEXT("nativeABIHash"), TEXT("sdkContractSha256"), TEXT("buildPublicKey")})
	{
		if (!HasText(**Game, Key, Release->GetStringField(Key)))
		{
			return Fail(Result, ELoadError::Incompatible, FString::Printf(TEXT("The release differs in %s."), Key));
		}
	}
	if (TargetIndex == HostIndex && !FJsonValue::CompareEqual(FJsonValueObject(Release), FJsonValueObject(*Game)))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("The cook inputs do not match the installed Game release."));
	}
	Package.Backend = HasText(**Game, TEXT("backend"), TEXT("Pak")) ? EBackend::Pak : EBackend::IoStore;
	Contents.CookPlatform = Spec.CookPlatform;
	if (bNative)
	{
		if (Package.Backend != EBackend::Pak)
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Native extensions require Pak releases."));
		}
		Contents.NativeFile = FString(TEXT("Native/Extension")) + Spec.NativeTarget().GetSuffix();
	}
	return true;
}

bool ReadIndex(const FJsonObject& Index, uint64 Limit, uint64& Offset, FLoadResult& Result, FArchiveContents& Contents,
               FPreparedPackage& OutPackage)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Index.TryGetArrayField(TEXT("entries"), Values) || Values->IsEmpty() || Values->Num() > MaxEntries)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("A target payload index has an invalid entry count."));
	}
	const FString StagePrefix = TEXT("Content/") + Contents.CookPlatform + TEXT("/");
	const FString ContentSegment = TEXT("/") + OutPackage.PluginName + TEXT("/Content/");
	bool bNeedsNative = !Contents.NativeFile.IsEmpty();
	TSet<FString> Paths;
	TSet<FString> FoldedPaths;
	FString PreviousPath;
	int32 TocCount = 0;
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FEntry Entry;
		if (!Value->TryGetObject(Object) || !Object->IsValid() ||
		    !(*Object)->TryGetStringField(TEXT("path"), Entry.Path) || !IsSafeRelativePath(Entry.Path) ||
		    !(*Object)->TryGetStringField(TEXT("sha256"), Entry.Digest) || !IsDigest(Entry.Digest) ||
		    (*Object)->Values.Num() != 3 || !ReadSize(**Object, TEXT("size"), Entry.Size) || Entry.Size == 0 ||
		    Offset > Limit || Entry.Size > Limit - Offset ||
		    (!PreviousPath.IsEmpty() && PreviousPath.Compare(Entry.Path, ESearchCase::CaseSensitive) >= 0) ||
		    FoldedPaths.Contains(Entry.Path.ToLower()))
		{
			return Fail(Result, ELoadError::InvalidArchive,
			            TEXT("The index contains an invalid path or payload range."));
		}
		Entry.Offset = Offset;
		Offset += Entry.Size;
		PreviousPath = Entry.Path;
		Paths.Add(Entry.Path);
		FoldedPaths.Add(Entry.Path.ToLower());
		if (Entry.Path.StartsWith(NativePrefix, ESearchCase::CaseSensitive))
		{
			if (!bNeedsNative || !Entry.Path.Equals(Contents.NativeFile, ESearchCase::CaseSensitive) ||
			    Entry.Size > MaxNativeExtensionBytes)
			{
				return Fail(Result, ELoadError::InvalidArchive, TEXT("Invalid native extension payload."));
			}
			bNeedsNative = false;
		}
		else
		{
			const int32 ContentStart = Entry.Path.Find(ContentSegment, ESearchCase::IgnoreCase);
			if (!Entry.Path.StartsWith(StagePrefix, ESearchCase::CaseSensitive) || ContentStart < StagePrefix.Len())
			{
				return Fail(Result, ELoadError::InvalidArchive, TEXT("A staged file is outside the mod content root."));
			}
			const FString ContentPath =
			    Entry.Path.Mid(StagePrefix.Len(), ContentStart + ContentSegment.Len() - StagePrefix.Len());
			if (OutPackage.ContentRelativePath.IsEmpty())
			{
				OutPackage.ContentRelativePath = ContentPath;
			}
			else if (!OutPackage.ContentRelativePath.Equals(ContentPath, ESearchCase::CaseSensitive))
			{
				return Fail(Result, ELoadError::InvalidArchive,
				            TEXT("The archive contains more than one content root."));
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
		}
		Contents.Entries.Add(MoveTemp(Entry));
	}
	if (OutPackage.Containers.IsEmpty() || OutPackage.Containers.Num() > MaxContainers || bNeedsNative)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The native payload or container set is invalid."));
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

void ResolvePaths(const FString& Root, const FArchiveContents& Contents, FPreparedPackage& Package,
                  FMountedPackage& Mounted)
{
	Package.StageRoot = FPaths::Combine(Root, TEXT("Content"), Contents.CookPlatform);
	for (FNativeContainer& Container : Package.Containers)
	{
		Container.PakPath = Root / Container.PakPath;
		if (!Container.TocPath.IsEmpty())
		{
			Container.TocPath = Root / Container.TocPath;
		}
	}
	if (!Contents.NativeFile.IsEmpty())
	{
		for (const FEntry& Entry : Contents.Entries)
		{
			if (Entry.Path == Contents.NativeFile)
			{
				auto Code = MakeShared<FNativeCode, ESPMode::ThreadSafe>();
				Code->Path = Root / Contents.NativeFile;
				Code->Digest = Entry.Digest;
				Mounted.NativeCode = Code;
				break;
			}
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

bool PrepareCache(IFileHandle& Input, const TArray<FEntry>& Entries, FPreparationBudget Budget, FLoadResult& Result,
                  FString& OutCacheDirectory)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(StorageDirectory(true), TEXT("ModCache")));
	if (!Files.CreateDirectoryTree(*Root) || !Files.DirectoryExists(*Root) || IsLink(Files, Root))
	{
		return Fail(Result, ELoadError::CacheFailure, TEXT("The mod cache root could not be prepared."));
	}
	OutCacheDirectory = Root / (Result.Package.ArchiveSha256 + TEXT("-") + Native::GetHostArchitecture() + TEXT("-") +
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
		// Only this operation's unpublished directory is eligible for deletion.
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
			return Fail(Result, ELoadError::IntegrityFailure, TEXT("A payload does not match its SHA-256 digest."));
		}
	}
	if (!Files.MoveFile(*OutCacheDirectory, *Pending) && !VerifyCache(Files, OutCacheDirectory, Entries, Budget))
	{
		return FailTransfer(Result, Budget, ELoadError::CacheFailure,
		                    TEXT("The verified cache directory could not be committed."));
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
	    Policy.Selection.Required.Num() > 128)
	{
		return Fail(Result, ELoadError::InvalidPolicy, TEXT("The package selection exceeds the configured limit."));
	}
	for (const auto& [Id, Digest] : Policy.Selection.Archives)
	{
		if (!IsIdentifier(Id) || Id != Id.ToLower() || !IsDigest(Digest))
		{
			return Fail(Result, ELoadError::InvalidPolicy, TEXT("A package pin has an invalid Mod ID or digest."));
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
	if (Path.IsEmpty() || Path.Len() > 512 || Path[0] == '/' || Path.EndsWith(TEXT("/")) || Path.Contains(TEXT("..")) ||
	    Path.Contains(TEXT("\\")) || Path.Contains(TEXT(":")) ||
	    !Algo::AllOf(Path, [](TCHAR Char) { return Char >= 32 && Char != 127; }))
	{
		return false;
	}
	const FString String(Path);
	if (FTCHARToUTF8(*String).Length() > 512 || !FPaths::ValidatePath(String))
	{
		return false;
	}
	TArray<FString> Components;
	String.ParseIntoArray(Components, TEXT("/"), false);
	return Components.Num() <= 32 && Algo::AllOf(Components,
	                                             [](const FString& Component)
	                                             {
		                                             return !Component.IsEmpty() && !Component.EndsWith(TEXT(".")) &&
		                                                    !FChar::IsWhitespace(Component[0]) &&
		                                                    !FChar::IsWhitespace(Component[Component.Len() - 1]);
	                                             });
}

bool FPreparationBudget::IsExpired() const
{
	return (Cancellation && Cancellation->Load()) || FPlatformTime::Seconds() >= Deadline;
}

bool PrepareArchive(const FLoadPolicy& Policy, FPreparationBudget Budget, FLoadResult& Result,
                    FPreparedPackage& OutPackage, const TSet<FString>* MountedIds)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	TUniquePtr<IFileHandle> Input;
	if (FPaths::GetExtension(Result.Path).Equals(TEXT("mod"), ESearchCase::IgnoreCase) && !IsLink(Files, Result.Path))
	{
		Input.Reset(Files.OpenRead(*Result.Path));
	}
	if (!Input)
	{
		return Fail(Result, ELoadError::InputUnavailable, TEXT("A physical .mod archive could not be opened."));
	}
	const int64 FileSize = Input->Size();
	if (FileSize > static_cast<int64>(MaxArchiveSize))
	{
		return Fail(Result, ELoadError::LimitExceeded, TEXT("The mod archive exceeds 64 GiB."));
	}
	FArchiveLayout Layout;
	TArray<uint8> Header, ManifestBytes, IndexBytes, Signature;
	if (FileSize < static_cast<int64>(HeaderSize) || !ReadBytes(*Input, 0, HeaderSize, Header) ||
	    !ReadLayout(Header, FileSize, Layout) || !ReadBytes(*Input, HeaderSize, Layout.ManifestSize, ManifestBytes) ||
	    !ReadBytes(*Input, Layout.IndexOffset, Layout.IndexSize, IndexBytes) ||
	    !ReadBytes(*Input, Layout.IndexOffset + Layout.IndexSize, SignatureSize, Signature))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Expected a complete signed UMFMOD v5 archive."));
	}
	TSharedPtr<FJsonObject> Release;
	const int32 HostIndex = ReadHostRelease(Release);
	if (HostIndex == INDEX_NONE)
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Missing or incompatible host ModRuntimeRelease.json."));
	}
	FSha256 Whole;
	Whole.Update(Header.GetData(), Header.Num());
	Whole.Update(ManifestBytes.GetData(), ManifestBytes.Num());
	FSha256 Metadata = Whole;
	Metadata.Update(IndexBytes.GetData(), IndexBytes.Num());
	if (!VerifySignature(Release->GetStringField(TEXT("buildPublicKey")), Metadata.Finish(), Signature))
	{
		return Fail(Result, ELoadError::Untrusted, TEXT("The publisher signature on this package is invalid."));
	}
	TSharedPtr<FJsonObject> Manifest, Index;
	const TArray<TSharedPtr<FJsonValue>>* Groups = nullptr;
	if (!ReadObject(ManifestBytes, Manifest) || !ReadObject(IndexBytes, Index) || Index->Values.Num() != 1 ||
	    !Index->TryGetArrayField(TEXT("targets"), Groups) ||
	    Groups->Num() > static_cast<int32>(UE_ARRAY_COUNT(Targets)))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Invalid target payload index."));
	}
	bool bNative = false;
	FString Plugin;
	if (!ReadManifest(*Manifest, Result, Plugin, bNative))
	{
		return false;
	}
	if (bNative && !Policy.bAllowNativeExtensions)
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("This host has not authorized native extensions."));
	}
	uint64 Offset = HeaderSize + Layout.ManifestSize;
	const FString ManifestHash = HashBytes(ManifestBytes);
	FArchiveContents Selected;
	int32 Count = 0;
	int32 PreviousTarget = INDEX_NONE;
	bool bHasHostTarget = false;
	for (const TSharedPtr<FJsonValue>& Value : *Groups)
	{
		const TSharedPtr<FJsonObject>* Group = nullptr;
		FPreparedPackage Package;
		Package.PluginName = Plugin;
		FArchiveContents Contents;
		int32 TargetIndex = INDEX_NONE;
		if (!Value->TryGetObject(Group) || !*Group)
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Missing target descriptor."));
		}
		if (!ReadProfile(**Group, ManifestHash, Release, HostIndex, bNative, TargetIndex, Contents, Package, Result))
		{
			return false;
		}
		if (TargetIndex <= PreviousTarget)
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Target payloads are duplicated or out of order."));
		}
		PreviousTarget = TargetIndex;
		if (!ReadIndex(**Group, Layout.IndexOffset, Offset, Result, Contents, Package))
		{
			return false;
		}
		Count += Contents.Entries.Num();
		if (Count > MaxEntries)
		{
			return Fail(Result, ELoadError::LimitExceeded, TEXT("Too many package entries."));
		}
		const FTargetSpec& Spec = Targets[TargetIndex];
		for (const FEntry& Entry : Contents.Entries)
		{
			FSha256 Hash;
			if (!Input->Seek(Entry.Offset) || !Transfer(*Input, Entry.Size, Hash, Budget, nullptr, &Whole) ||
			    !Hash.Finish().Equals(Entry.Digest, ESearchCase::CaseSensitive))
			{
				return FailTransfer(Result, Budget, ELoadError::IntegrityFailure,
				                    FString::Printf(TEXT("Invalid payload for %s/%s: %s"), Spec.Platform,
				                                    Spec.Architecture, *Entry.Path));
			}
			if (Entry.Path == Contents.NativeFile &&
			    !Native::MatchesImage(Native::FImageFile(*Input, Entry.Offset, Entry.Size), Spec.NativeTarget()))
			{
				return Fail(Result, ELoadError::Incompatible, TEXT("Native image differs from its declared target."));
			}
		}
		if (TargetIndex == HostIndex)
		{
			bHasHostTarget = true;
			Selected = MoveTemp(Contents);
			OutPackage = MoveTemp(Package);
		}
	}
	if (Offset != Layout.IndexOffset)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The target index does not cover all payload bytes."));
	}
	if (!bHasHostTarget)
	{
		return Fail(Result, ELoadError::Incompatible,
		            FString::Printf(TEXT("No target payload for the current host %s/%s."), Targets[HostIndex].Platform,
		                            Targets[HostIndex].Architecture));
	}
	Whole.Update(IndexBytes.GetData(), IndexBytes.Num());
	Whole.Update(Signature.GetData(), Signature.Num());
	Result.Package.ArchiveSha256 = Whole.Finish();
	if (Result.Package.ArchiveSha256.IsEmpty() ||
	    (ShouldEnforcePackageAllowlist(Policy) &&
	     !Policy.TrustedPackageSha256.ContainsByPredicate(
	         [&Result](const FString& Trusted)
	         { return Trusted.Equals(Result.Package.ArchiveSha256, ESearchCase::IgnoreCase); })))
	{
		return Fail(Result, ELoadError::Untrusted, TEXT("The package digest was not approved by this host."));
	}
	if (MountedIds && MountedIds->Contains(Result.Package.ModId))
	{
		OutPackage.bSkipped = true;
		return true;
	}
	FString Directory;
	if (!PrepareCache(*Input, Selected.Entries, Budget, Result, Directory))
	{
		return false;
	}
	ResolvePaths(Directory, Selected, OutPackage, Result.Package);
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
	if (ReadHostRelease(Release) == INDEX_NONE)
	{
		Error = TEXT("Install the publisher's ModRuntimeRelease.json for this game and architecture.");
		return false;
	}
	OutBackend = HasText(*Release, TEXT("backend"), TEXT("Pak")) ? EBackend::Pak : EBackend::IoStore;
	return true;
}

bool Mod::Loader::IModLoaderModule::ReadGameplayRelease(FGameplayRelease& OutRelease)
{
	using namespace Private;
	TSharedPtr<FJsonObject> Release;
	if (ReadHostRelease(Release) == INDEX_NONE)
	{
		return false;
	}
	FString Digest;
	if (GConfig)
	{
		GConfig->GetString(TEXT("ModLoader"), TEXT("NetworkBaseCompatibilitySha256"), Digest, GGameIni);
	}
	if (Digest.IsEmpty())
	{
		Digest = Release->GetStringField(TEXT("baseRegistrySha256"));
	}
	Digest.ToLowerInline();
	if (!IsDigest(Digest))
	{
		return false;
	}
	OutRelease = {Release->GetStringField(TEXT("baseReleaseVersion")), MoveTemp(Digest)};
	return true;
}

#if WITH_EDITOR
bool Mod::Loader::InspectModCook(const FString& Directory, FString& Error)
{
	using namespace Private;
	TArray<uint8> Logical, Index, Base;
	TSharedPtr<FJsonObject> Manifest, Group, Release;
	if (!ReadFileBytes(Directory / TEXT("Manifest.json"), MaxManifestSize, Logical) ||
	    !ReadFileBytes(Directory / TEXT("Group.json"), MaxIndexSize, Index) ||
	    !ReadFileBytes(Directory / TEXT("Release.json"), 64 * 1024, Base) || !ReadObject(Logical, Manifest) ||
	    !ReadObject(Index, Group) || !ReadObject(Base, Release))
	{
		Error = TEXT("Missing or invalid cook inspection inputs.");
		return false;
	}
	const int32 ExpectedTargetIndex = FindTarget(*Release);
	if (ExpectedTargetIndex != INDEX_NONE && CheckRelease(*Release, Targets[ExpectedTargetIndex]))
	{
		const FTargetSpec& Spec = Targets[ExpectedTargetIndex];
		FLoadResult Result;
		FPreparedPackage Package;
		FArchiveContents Contents;
		bool bNative = false;
		int32 TargetIndex = INDEX_NONE;
		if (!ReadManifest(*Manifest, Result, Package.PluginName, bNative) ||
		    !ReadProfile(*Group, HashBytes(Logical), Release, ExpectedTargetIndex, bNative, TargetIndex, Contents,
		                 Package, Result))
		{
			Error = Result.Detail;
			return false;
		}
		if (TargetIndex != ExpectedTargetIndex)
		{
			Error = TEXT("The cook profile target differs from the published release.");
			return false;
		}
		uint64 Offset = 0;
		if (!ReadIndex(*Group, MaxArchiveSize, Offset, Result, Contents, Package))
		{
			Error = Result.Detail;
			return false;
		}
		const FString Root = Directory / TEXT("Payload");
		auto& Files = IPlatformFile::GetPlatformPhysical();
		if (!VerifyCache(Files, Root, Contents.Entries, {FPlatformTime::Seconds() + 3600.0}))
		{
			Error = TEXT("The staged files differ from the target index.");
			return false;
		}
		ResolvePaths(Root, Contents, Package, Result.Package);
		if (bNative)
		{
			TUniquePtr<IFileHandle> Image(Files.OpenRead(*Result.Package.NativeCode->Path));
			if (!Image || !Native::MatchesImage(Native::FImageFile(*Image), Spec.NativeTarget()))
			{
				Error = TEXT("Invalid native extension machine or image format.");
				return false;
			}
			const FString& ImagePath = Result.Package.NativeCode->Path;
			const bool bArm64 = Spec.NativeTarget().Architecture == Native::EArchitecture::Arm64;
			bool bImportsValid = false;
#if PLATFORM_WINDOWS || PLATFORM_LINUX
			if (Spec.Image == Native::EImageFormat::Elf)
			{
				bImportsValid = ValidateElfImports(ImagePath, bArm64, Error);
			}
#endif
#if PLATFORM_WINDOWS || PLATFORM_MAC
			if ((PLATFORM_WINDOWS && Spec.Image == Native::EImageFormat::Pe) ||
			    (PLATFORM_MAC && Spec.Image == Native::EImageFormat::MachO))
			{
				bImportsValid = ValidateNativeImports(ImagePath, bArm64, Error);
			}
#endif
			if (!bImportsValid)
			{
				if (Error.IsEmpty())
				{
					Error = TEXT("This build node cannot validate the extension imports.");
				}
				return false;
			}
		}
		const bool bValid = InspectCookedContent(Package, Result);
		Error = Result.Detail;
		return bValid;
	}
	Error = TEXT("No cook target matches the published release and running UE build.");
	return false;
}
#endif

bool Mod::Loader::Private::VerifyNativeExtension(const FMountedPackage& Package)
{
	using namespace Mod::Loader::Private;
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (!Package.HasNativeExtension() || !IsDigest(Package.NativeCode->Digest) || Package.NativeCode->Path.IsEmpty() ||
	    IsLink(Files, Package.NativeCode->Path))
	{
		return false;
	}
	TUniquePtr<IFileHandle> File(Files.OpenRead(*Package.NativeCode->Path));
	FSha256 Hash;
	return File && File->Size() > 0 && File->Size() <= MaxNativeExtensionBytes &&
	       Transfer(*File, File->Size(), Hash, {FPlatformTime::Seconds() + 5.0}) &&
	       Hash.Finish().Equals(Package.NativeCode->Digest, ESearchCase::IgnoreCase);
}

FString Mod::Loader::HashPackagePlan(const FString& CanonicalPlan)
{
	const FTCHARToUTF8 Bytes(*CanonicalPlan);
	Private::FSha256 Hash;
	return Hash.Update(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()) ? Hash.Finish() : FString();
}
