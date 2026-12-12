// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveReader.cpp
 * @brief Reads the UMFMOD header, manifest and ordered payload index
 * without mounting or extracting files.
 */
#include "ModArchiveReader.h"

#include "Algo/AllOf.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ModPackageExtensions.h"
#include "ModPackageIdentity.h"
#include "Serialization/JsonSerializer.h"

namespace Mod::Loader::Private::Archive
{
static bool IsAsciiLetter(TCHAR Value)
{
	return (Value >= 'A' && Value <= 'Z') || (Value >= 'a' && Value <= 'z');
}

static bool IsAsciiDigit(TCHAR Value)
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

static bool IsModuleName(FStringView Name)
{
	return !Name.IsEmpty() && Name.Len() <= 64 && IsAsciiLetter(Name[0]) &&
	       Algo::AllOf(Name, [](TCHAR Char) { return IsAsciiLetter(Char) || IsAsciiDigit(Char) || Char == '_'; });
}

bool IsDigest(FStringView Value)
{
	return Value.Len() == 64 &&
	       Algo::AllOf(Value, [](TCHAR Char)
	                   { return IsAsciiDigit(Char) || (Char >= 'a' && Char <= 'f') || (Char >= 'A' && Char <= 'F'); });
}

static bool IsVersion(const FString& Value)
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

bool ReadJsonText(const FString& Text, TSharedPtr<FJsonObject>& OutObject)
{
	// The DOM overwrites duplicate keys. Bound nesting and token count and reject ambiguous
	// objects before allocating the tree, including in a profile embedded as a JSON string.
	const auto Reader = TJsonReaderFactory<>::Create(Text);
	TArray<TOptional<TSet<FString>>> Scopes;
	EJsonNotation Notation;
	int32 Tokens = 0;
	while (Reader->ReadNext(Notation))
	{
		if (Notation == EJsonNotation::Error || ++Tokens > MaxEntries * 5 + 1024)
		{
			return false;
		}
		if (Notation == EJsonNotation::ObjectEnd || Notation == EJsonNotation::ArrayEnd)
		{
			if (Scopes.IsEmpty())
			{
				return false;
			}
			Scopes.Pop(EAllowShrinking::No);
			continue;
		}
		if (!Scopes.IsEmpty() && Scopes.Last().IsSet())
		{
			const FString& Key = Reader->GetIdentifier();
			bool bDuplicate = false;
			Scopes.Last()->Add(Key, &bDuplicate);
			if (Key.IsEmpty() || bDuplicate)
			{
				return false;
			}
		}
		if (Notation == EJsonNotation::ObjectStart || Notation == EJsonNotation::ArrayStart)
		{
			if (Scopes.Num() >= 32)
			{
				return false;
			}
			auto& Scope = Scopes.AddDefaulted_GetRef();
			if (Notation == EJsonNotation::ObjectStart)
			{
				Scope.Emplace();
			}
		}
	}
	return Scopes.IsEmpty() && Reader->GetErrorMessage().IsEmpty() &&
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
	       ReadJsonText(FString(Text.Length(), Text.Get()), OutObject);
}

namespace
{
// Both revisions have the same fixed-width little-endian header and a trailing index.
constexpr uint64 HeaderSize = 64;
constexpr uint64 MaxArchiveSize = 64ull * 1024 * 1024 * 1024;
constexpr uint64 MaxManifestSize = 1024 * 1024;
constexpr uint64 MaxIndexSize = 64 * 1024 * 1024;
constexpr int32 MaxContainers = 128;
constexpr int32 MaxLifecycleClasses = 64;
constexpr TCHAR NativePrefix[] = TEXT("Native/");
constexpr uint8 Magic[] = {'U', 'M', 'F', 'M', 'O', 'D', 0, 0};

/** @brief Version 5 allowed desktop publisher subsets. Version 6 reserves
 * the field as zero.
 */
enum class EPackageKind : uint64
{
	All = 0,
	MacOS = 1,
	WindowsLinux = 2,
};

/** @brief Byte ranges validated against the physical file size before any
 * variable-sized reads.
 */
struct FArchiveLayout
{
	uint64 ManifestSize = 0;
	uint64 IndexOffset = 0;
	uint64 IndexSize = 0;
};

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
	if (FMemory::Memcmp(Header.GetData(), Magic, sizeof(Magic)) != 0 ||
	    (Version != 0 && Version != LegacyVersion && Version != GuidVersion) ||
	    ReadUInt64(Header.GetData() + 8) != VersionAndHeaderSize || ReadUInt64(Header.GetData() + 16) != HeaderSize ||
	    ReadUInt64(Header.GetData() + 48) != FileSize ||
	    (Kind != EPackageKind::All &&
	     (Version == GuidVersion || (Kind != EPackageKind::MacOS && Kind != EPackageKind::WindowsLinux))))
	{
		return false;
	}
	OutLayout.ManifestSize = ReadUInt64(Header.GetData() + 24);
	OutLayout.IndexOffset = ReadUInt64(Header.GetData() + 32);
	OutLayout.IndexSize = ReadUInt64(Header.GetData() + 40);
	return OutLayout.ManifestSize > 0 && OutLayout.ManifestSize <= MaxManifestSize && OutLayout.IndexSize > 0 &&
	       OutLayout.IndexSize <= MaxIndexSize && OutLayout.IndexOffset >= HeaderSize + OutLayout.ManifestSize &&
	       OutLayout.IndexOffset <= FileSize && OutLayout.IndexSize == FileSize - OutLayout.IndexOffset;
}

bool ReadBytes(IFileHandle& File, uint64 Offset, uint64 Size, TArray<uint8>& OutBytes)
{
	OutBytes.SetNumUninitialized(static_cast<int32>(Size));
	return File.Seek(Offset) && File.Read(OutBytes.GetData(), Size);
}

bool ReadSize(const FJsonObject& Object, const TCHAR* Key, uint64& OutSize)
{
	double Number = 0;
	if (!Object.HasTypedField<EJson::Number>(Key) || !Object.TryGetNumberField(Key, Number) ||
	    !FMath::IsFinite(Number) || Number <= 0 || Number > static_cast<double>(MaxArchiveSize))
	{
		return false;
	}
	OutSize = static_cast<uint64>(Number);
	return static_cast<double>(OutSize) == Number;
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
		if (Entry->Type != EJson::String || !Entry->TryGetString(Path) || Path.Len() > 512 ||
		    !Path.StartsWith(Package.PackageRoot, ESearchCase::CaseSensitive) ||
		    !Path.Split(TEXT("."), &PackageName, &ClassName) ||
		    !FPackageName::IsValidTextForLongPackageName(PackageName) ||
		    (Package.Guid.IsValid() &&
		     !IsSafeRelativePath(FStringView(PackageName).RightChop(Package.PackageRoot.Len()))) ||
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

bool ReadGuidIdentity(const FJsonObject& Manifest, FMountedPackage& Package, FString& Plugin)
{
	if (!Manifest.HasTypedField<EJson::String>(TEXT("guid")) ||
	    !Manifest.TryGetStringField(TEXT("guid"), Package.ModId) || !ParseModGuid(Package.ModId, Package.Guid) ||
	    !Package.ModId.Equals(Package.Guid.ToString(EGuidFormats::Digits).ToLower(), ESearchCase::CaseSensitive) ||
	    !Manifest.HasTypedField<EJson::String>(TEXT("name")) ||
	    !Manifest.TryGetStringField(TEXT("name"), Package.DisplayName) || !IsModuleName(Package.DisplayName))
	{
		return false;
	}
	Plugin = TEXT("Mod_") + Package.ModId;
	Package.PackageRoot = TEXT("/") + Plugin + TEXT("/");
	return true;
}

bool ReadLegacyIdentity(const FJsonObject& Manifest, FMountedPackage& Package, FString& Plugin)
{
	if (!Manifest.TryGetStringField(TEXT("pluginName"), Plugin) || !IsModuleName(Plugin) ||
	    !Manifest.TryGetStringField(TEXT("modId"), Package.ModId) ||
	    !Package.ModId.Equals(Plugin.ToLower(), ESearchCase::CaseSensitive) ||
	    !Manifest.TryGetStringField(TEXT("packageRoot"), Package.PackageRoot) ||
	    !Package.PackageRoot.Equals(TEXT("/") + Plugin + TEXT("/"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	Package.DisplayName = Plugin;
	return true;
}

bool ReadManifest(const FJsonObject& Manifest, uint8 Version, FLoadResult& Result, FString& Plugin)
{
	FMountedPackage& Package = Result.Package;
	Package.Extensions.bDeclared = Manifest.HasField(TEXT("extensions"));
	const bool bV6 = Version == GuidVersion;
	const int32 FieldCount = (bV6 ? 7 : 9) + (Package.Extensions.bDeclared ? 1 : 0);
	if (Manifest.Values.Num() != FieldCount || !IsSchema(Manifest, TEXT("UMF.ModPackage"), Version) ||
	    !Manifest.HasTypedField<EJson::String>(TEXT("version")) ||
	    !Manifest.TryGetStringField(TEXT("version"), Package.Version) || !IsVersion(Package.Version) ||
	    !Manifest.HasTypedField<EJson::Boolean>(TEXT("native")) ||
	    !Manifest.TryGetBoolField(TEXT("native"), Package.bDeclaresNative))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Invalid shared Mod identity, schema or version."));
	}
	if (bV6 ? !ReadGuidIdentity(Manifest, Package, Plugin) : !ReadLegacyIdentity(Manifest, Package, Plugin))
	{
		return Fail(Result, ELoadError::InvalidArchive,
		            bV6 ? TEXT("Expected a nonzero lowercase 32-digit Mod GUID and a valid project name.")
		                : TEXT("Invalid shared Mod identity."));
	}
	if (!ReadLifecycleClasses(Manifest, Result))
	{
		return false;
	}
	if (Package.Extensions.bDeclared)
	{
		const TSharedPtr<FJsonObject>* Extensions = nullptr;
		if (!Manifest.TryGetObjectField(TEXT("extensions"), Extensions) || !*Extensions ||
		    !(*Extensions)->HasTypedField<EJson::Number>(TEXT("schemaVersion")))
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Missing or invalid extensions schema version."));
		}
		// The shared extension decoder uses the validated GUID to select schema 3 and
		// canonicalize references before checking for duplicates and self-dependencies.
		if (!ReadExtensions(Manifest, Result))
		{
			return false;
		}
	}
	return !Package.bDeclaresNative ||
	       (Package.Extensions.bDeclared && (bV6 || Package.Extensions.SchemaVersion == (Version == 0 ? 0 : 2))) ||
	       Fail(Result, ELoadError::InvalidArchive,
	            TEXT("Native Mod code requires the matching extension declaration."));
}

bool ReadEntry(const FJsonObject& Object, bool bV6, uint64 Limit, uint64& Offset, FEntry& Entry)
{
	if (Object.Values.Num() != (bV6 ? 2 : 3) || !Object.HasTypedField<EJson::String>(TEXT("path")) ||
	    !Object.TryGetStringField(TEXT("path"), Entry.Path) || !IsSafeRelativePath(Entry.Path) ||
	    !ReadSize(Object, TEXT("size"), Entry.Size) || Offset > Limit || Entry.Size > Limit - Offset)
	{
		return false;
	}
	if (!bV6 && (!Object.TryGetStringField(TEXT("sha256"), Entry.Digest) || !IsDigest(Entry.Digest)))
	{
		return false;
	}
	// No offsets come from the index. Every entry immediately follows its predecessor.
	Entry.Offset = Offset;
	Offset += Entry.Size;
	return true;
}

/** @brief Per-target structural checks. Paths are relative until every
 * target in the archive is validated.
 */
struct FContainerIndex
{
	FString StagePrefix;
	FString ContentSegment;
	TSet<FString> Paths;
	TSet<FString> FoldedPaths;
	int32 TocCount = 0;

	bool RecordContent(const FString& Path, FPreparedPackage& Package, FLoadResult& Result)
	{
		const bool bV6 = Result.Package.Guid.IsValid();
		const int32 ContentStart =
		    Path.Find(ContentSegment, bV6 ? ESearchCase::CaseSensitive : ESearchCase::IgnoreCase);
		if (!Path.StartsWith(StagePrefix, ESearchCase::CaseSensitive) || ContentStart < StagePrefix.Len())
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("A staged file is outside the mod content root."));
		}
		const FString ContentPath =
		    Path.Mid(StagePrefix.Len(), ContentStart + ContentSegment.Len() - StagePrefix.Len());
		if (Package.ContentRelativePath.IsEmpty())
		{
			Package.ContentRelativePath = ContentPath;
		}
		else if (!Package.ContentRelativePath.Equals(ContentPath, ESearchCase::CaseSensitive))
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("The target contains more than one content root."));
		}
		const FString Extension = FPaths::GetExtension(Path);
		if (FPaths::GetBaseFilename(Path).IsEmpty() || Path.EndsWith(TEXT("_P.pak"), ESearchCase::IgnoreCase) ||
		    (Extension != TEXT("pak") && Extension != TEXT("utoc") && Extension != TEXT("ucas") &&
		     Extension != TEXT("sig")))
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Unexpected loose file or patch container."));
		}
		if ((Extension == TEXT("utoc") || Extension == TEXT("ucas")) && Package.Backend == EBackend::Pak)
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("A Pak package contains IoStore payloads."));
		}
		if (Extension == TEXT("pak"))
		{
			if (Package.Containers.Num() == MaxContainers)
			{
				return Fail(Result, ELoadError::LimitExceeded, TEXT("Too many containers in a target."));
			}
			Package.Containers.Add({Path, {}});
		}
		if (Extension == TEXT("utoc"))
		{
			++TocCount;
		}
		Paths.Add(Path);
		return true;
	}

	bool PairContainers(FPreparedPackage& Package, FLoadResult& Result) const
	{
		if (Package.Containers.IsEmpty())
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("The cooked target has no Pak container."));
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
		for (FNativeContainer& Container : Package.Containers)
		{
			const FString Toc = FPaths::ChangeExtension(Container.PakPath, TEXT("utoc"));
			if (Paths.Contains(Toc))
			{
				if (!Paths.Contains(FPaths::ChangeExtension(Toc, TEXT("ucas"))))
				{
					return Fail(Result, ELoadError::InvalidArchive,
					            TEXT("An IoStore table is missing its data payload."));
				}
				Container.TocPath = Toc;
				++PairedCount;
			}
		}
		if (PairedCount != TocCount || (Package.Backend == EBackend::IoStore && PairedCount == 0))
		{
			return Fail(Result, ELoadError::InvalidArchive,
			            TEXT("The IoStore and Pak payloads do not form container pairs."));
		}
		return true;
	}
};

bool RecordNative(const FEntry& Entry, FArchiveContents& Contents, FLoadResult& Result)
{
	const FTargetSpec& Spec = Targets[Contents.TargetIndex];
	const FString Expected = FString(TEXT("Native/Extension")) + Spec.NativeTarget().GetSuffix();
	if (!Result.Package.bDeclaresNative || Contents.NativeIndex != INDEX_NONE ||
	    Spec.Image == Native::EImageFormat::None || !Entry.Path.Equals(Expected, ESearchCase::CaseSensitive) ||
	    Entry.Size > MaxNativeExtensionBytes)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Unexpected, duplicated or oversized native library."));
	}
	Contents.NativeIndex = Contents.Entries.Num();
	return true;
}

bool ReadIndex(const FJsonObject& Group, uint64 Limit, uint64& Offset, FArchiveContents& Contents, FLoadResult& Result)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Group.TryGetArrayField(TEXT("entries"), Values) || Values->IsEmpty() || Values->Num() > MaxEntries)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("A target payload index has an invalid entry count."));
	}
	const FTargetSpec& Spec = Targets[Contents.TargetIndex];
	FContainerIndex Index;
	Index.StagePrefix = FString(TEXT("Content/")) + Spec.CookPlatform + TEXT("/");
	Index.ContentSegment = TEXT("/") + Contents.Prepared.PluginName + TEXT("/Content/");
	Contents.Entries.Reserve(Values->Num());
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FEntry Entry;
		if (!Value->TryGetObject(Object) || !*Object ||
		    !ReadEntry(**Object, Result.Package.Guid.IsValid(), Limit, Offset, Entry))
		{
			return Fail(Result, ELoadError::InvalidArchive,
			            TEXT("The index contains an invalid path or payload range."));
		}
		bool bDuplicate = false;
		Index.FoldedPaths.Add(Entry.Path.ToLower(), &bDuplicate);
		if (bDuplicate || (!Contents.Entries.IsEmpty() &&
		                   Contents.Entries.Last().Path.Compare(Entry.Path, ESearchCase::CaseSensitive) >= 0))
		{
			return Fail(Result, ELoadError::InvalidArchive,
			            TEXT("The index contains an invalid path or payload range. Paths must be unique and sorted."));
		}
		if (Entry.Path.StartsWith(NativePrefix, ESearchCase::CaseSensitive))
		{
			if (!RecordNative(Entry, Contents, Result))
			{
				return false;
			}
		}
		else if (!Index.RecordContent(Entry.Path, Contents.Prepared, Result))
		{
			return false;
		}
		Contents.Entries.Add(MoveTemp(Entry));
	}
	if (Result.Package.bDeclaresNative && Contents.NativeIndex == INDEX_NONE)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The target is missing its declared native image."));
	}
	if (Contents.bIndependentCook && Contents.NativeIndex != INDEX_NONE && Contents.Entries.Num() == 1)
	{
		const FMountedPackage& Package = Result.Package;
		if (!Package.LifecycleClasses.IsEmpty() || !Package.Extensions.Patches.IsEmpty() ||
		    Package.Extensions.Content.ContainsByPredicate([](const auto& Item) { return !Item.Asset.IsNull(); }))
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("A native-only target declares cooked assets."));
		}
		return true;
	}
	return Index.PairContainers(Contents.Prepared, Result);
}

bool ReadMetadata(IFileHandle& Input, FArchiveBytes& Bytes, FLoadResult& Result)
{
	const int64 FileSize = Input.Size();
	if (FileSize > static_cast<int64>(MaxArchiveSize))
	{
		return Fail(Result, ELoadError::LimitExceeded, TEXT("The mod archive exceeds 64 GiB."));
	}
	FArchiveLayout Layout;
	if (FileSize < static_cast<int64>(HeaderSize) || !ReadBytes(Input, 0, HeaderSize, Bytes.Header) ||
	    !ReadLayout(Bytes.Header, FileSize, Layout))
	{
		return Fail(Result, ELoadError::InvalidArchive,
		            TEXT("Expected a complete UMFMOD v0 archive, v5 archive or v6 archive."));
	}
	Bytes.IndexOffset = Layout.IndexOffset;
	if (!ReadBytes(Input, HeaderSize, Layout.ManifestSize, Bytes.Manifest) ||
	    !ReadBytes(Input, Layout.IndexOffset, Layout.IndexSize, Bytes.Index))
	{
		return Fail(Result, ELoadError::InputUnavailable, TEXT("Could not read the Mod manifest or payload index."));
	}
	return true;
}

bool CheckNativeImage(IFileHandle& Input, const FArchiveContents& Contents, FLoadResult& Result)
{
	const FEntry& Entry = Contents.Entries[Contents.NativeIndex];
	const FTargetSpec& Spec = Targets[Contents.TargetIndex];
	const Native::FImageFile Image(Input, Entry.Offset, Entry.Size);
	return Native::MatchesImage(Image, Spec.NativeTarget()) ||
	       Fail(Result, ELoadError::Incompatible,
	            FString::Printf(TEXT("Native image differs from its declared target %s/%s."), Spec.Platform,
	                            Spec.Architecture));
}

bool ReadTargets(IFileHandle& Input, const FArchiveBytes& Bytes, FPreparationBudget Budget, FLoadResult& Result,
                 FArchiveContents& Selected)
{
	TSharedPtr<FJsonObject> Index;
	const TArray<TSharedPtr<FJsonValue>>* Groups = nullptr;
	if (!ReadObject(Bytes.Index, Index) || Index->Values.Num() != 1 ||
	    !Index->TryGetArrayField(TEXT("targets"), Groups) ||
	    Groups->Num() > static_cast<int32>(UE_ARRAY_COUNT(Targets)))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Invalid target payload index."));
	}
	FHostRelease Host;
	FString Error;
	if (!ReadHostRelease(Host, Error))
	{
		return Fail(Result, ELoadError::Incompatible, MoveTemp(Error));
	}
	const FString Plugin = Selected.Prepared.PluginName;
	uint64 Offset = HeaderSize + Bytes.Manifest.Num();
	int32 Count = 0;
	int32 PreviousTarget = INDEX_NONE;
	for (const TSharedPtr<FJsonValue>& Value : *Groups)
	{
		if (Budget.IsExpired())
		{
			return Fail(Result, ELoadError::TimedOut, TEXT("Mod package inspection timed out."));
		}
		const TSharedPtr<FJsonObject>* Group = nullptr;
		if (!Value->TryGetObject(Group) || !*Group)
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Missing target descriptor."));
		}
		FArchiveContents Contents;
		Contents.Prepared.PluginName = Plugin;
		if (!ReadProfile(**Group, Host, Contents, Result))
		{
			return false;
		}
		if (Contents.TargetIndex <= PreviousTarget)
		{
			return Fail(Result, ELoadError::InvalidArchive, TEXT("Target payloads are duplicated or out of order."));
		}
		PreviousTarget = Contents.TargetIndex;
		if (!ReadIndex(**Group, Bytes.IndexOffset, Offset, Contents, Result))
		{
			return false;
		}
		Count += Contents.Entries.Num();
		if (Count > MaxEntries)
		{
			return Fail(Result, ELoadError::LimitExceeded, TEXT("Too many package entries."));
		}
		const bool bHost = Contents.TargetIndex == Host.TargetIndex;
		if (Contents.NativeIndex != INDEX_NONE && (bHost || Result.Package.Guid.IsValid()) &&
		    !CheckNativeImage(Input, Contents, Result))
		{
			return false;
		}
		if (bHost)
		{
			Selected = MoveTemp(Contents);
		}
	}
	if (Offset != Bytes.IndexOffset)
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("The target index does not cover all payload bytes."));
	}
	if (Selected.TargetIndex == INDEX_NONE)
	{
		const FTargetSpec& Target = Targets[Host.TargetIndex];
		return Fail(Result, ELoadError::Incompatible,
		            FString::Printf(TEXT("No target payload for the current host %s/%s. Required cook flavor: %s."),
		                            Target.Platform, Target.Architecture, Target.CookPlatform));
	}
	return true;
}
} // namespace

bool ReadArchive(IFileHandle& Input, FPreparationBudget Budget, FLoadResult& Result, FArchiveContents& Selected,
                 FArchiveBytes& Bytes)
{
	if (!ReadMetadata(Input, Bytes, Result))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Manifest;
	if (!ReadObject(Bytes.Manifest, Manifest))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Invalid target payload index or manifest encoding."));
	}
	return ReadManifest(*Manifest, Bytes.Header[8], Result, Selected.Prepared.PluginName) &&
	       ReadTargets(Input, Bytes, Budget, Result, Selected);
}
} // namespace Mod::Loader::Private::Archive
