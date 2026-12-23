// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageFormat.h
 * @brief UMFMOD v1 envelope shared verbatim by the host and the installed
 * author Editor.
 * @details The manifest and program files precede optional content and
 * the index. Content is a pair of portable sections or a single target's
 * cooked containers. Offsets are implicit and entries cannot overlap.
 */
#pragma once

#include "CoreMinimal.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformProperties.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"
#include "ModAssetReference.h"

/** @brief Wire constraints independent of the host loader and both execution
 * backends.
 */
namespace Mod::PackageWire
{
/** @brief Header and manifest advance together. Nested game releases and
 * extension contracts keep their own schemas.
 */
inline constexpr uint8 WireVersion = 1;
/// Fixed little-endian header including the eight-byte magic.
inline constexpr int32 HeaderSize = 56;
/// Maximum archive length in bytes, including both JSON sections.
inline constexpr int64 MaxArchiveSize = 64ll * 1024 * 1024 * 1024;
/// Maximum UTF-8 length of the shared manifest.
inline constexpr int32 MaxManifestSize = 1024 * 1024;
/// Maximum UTF-8 length of the payload index.
inline constexpr int32 MaxIndexSize = 64 * 1024 * 1024;
/// Aggregate program byte budget, shared across all executors.
inline constexpr int32 MaxProgramBytes = 64 * 1024 * 1024;
/// Maximum number of payloads across the whole archive.
inline constexpr int32 MaxEntries = 65536;
/// Section schema carried by portable asset archives.
inline constexpr uint32 PortableVersion = 1;
/// Maximum byte count for either portable section.
inline constexpr int32 MaxPortableSectionBytes = 1024 * 1024 * 1024;
/// Fixed path to the migrated source inventory.
inline constexpr TCHAR SourcePath[] = TEXT("Content/SourceContent.bin");
/// Fixed path to the relocatable asset graph.
inline constexpr TCHAR PortablePath[] = TEXT("Content/PortableContent.bin");
/// Maximum number of container sets in one package.
inline constexpr int32 MaxContainers = 128;
/// Bound on concrete class records, shared across executors.
inline constexpr int32 MaxImplementations = 1024;
/// Limit per implementation, independent of the number of siblings.
inline constexpr int32 MaxCallbacks = 1024;
/// Platform-independent game identity required for every package.
inline constexpr const TCHAR* GameIdentityFields[] = {TEXT("gameProjectId"), TEXT("baseReleaseVersion"),
                                                      TEXT("sdkVersion")};

/** @brief One immutable UE platform and architecture from the shared author
 * and loader catalog.
 */
struct FModCookTarget
{
	/// UBT platform used by the game release.
	const TCHAR* Platform;
	/// Architecture of the game executable.
	const TCHAR* Architecture;
	/// UE cook name, including a texture format where needed.
	const TCHAR* CookPlatform;

	/** @brief Format the cook target as a stable platform and CPU key.
	 * @return Canonical platform/architecture key for author requests and
	 * diagnostics.
	 */
	FString Name() const
	{
		return FString::Printf(TEXT("%s/%s"), Platform, Architecture);
	}
};

/// A package uses at most one entry, identified by platform and architecture.
inline constexpr FModCookTarget SupportedCookTargets[] = {
#include "ModPackageTargets.inl"
};

/** @brief Check whether the game has a native content writer.
 * @param Target Platform and CPU selected by the running host.
 * @return True if the game can build its own portable resources.
 */
inline bool SupportsPortableTarget(const FModCookTarget& Target)
{
	const FStringView Platform(Target.Platform);
	const FStringView Arch(Target.Architecture);
	return ((Platform == TEXT("Win64") || Platform == TEXT("Linux")) && Arch == TEXT("x64")) ||
	       ((Platform == TEXT("Mac") || Platform == TEXT("Android") || Platform == TEXT("IOS")) &&
	        Arch == TEXT("arm64"));
}

/** @brief Map the current build architecture to its package identifier.
 * @return The architecture of the current process, or an empty string for
 * unsupported CPUs.
 */
inline const TCHAR* HostArchitecture()
{
#if defined(_M_ARM64EC)
	return TEXT("");
#elif PLATFORM_64BITS && PLATFORM_CPU_ARM_FAMILY
	return TEXT("arm64");
#elif PLATFORM_64BITS && PLATFORM_CPU_X86_FAMILY
	return TEXT("x64");
#else
	return TEXT("");
#endif
}

/** @brief Select the cook entry for the current process.
 * @return The local Editor default or running game target. Unsupported
 * hosts have no native cook.
 */
inline const FModCookTarget* FindHostTarget()
{
#if WITH_EDITOR
	const FString Platform = ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName());
#else
	const FString Platform = ANSI_TO_TCHAR(FPlatformProperties::PlatformName());
#endif
	for (const FModCookTarget& Target : SupportedCookTargets)
	{
		if ((Platform.Equals(Target.Platform, ESearchCase::CaseSensitive) ||
		     Platform.Equals(Target.CookPlatform, ESearchCase::CaseSensitive)) &&
		    FCString::Strcmp(Target.Architecture, HostArchitecture()) == 0)
		{
			return &Target;
		}
	}
	return nullptr;
}

/** @brief Construct the package-relative content directory.
 * @param ProjectName Name of the project used for cooking.
 * @param PluginName GUID-based name of the cooked plugin.
 * @return The virtual root of the GUID-named plugin inside the author
 * project.
 */
inline FString ModContentRoot(const FString& ProjectName, const FString& PluginName)
{
	return ProjectName + TEXT("/Plugins/") + PluginName + TEXT("/Content/");
}

/** @brief Shared header fields. The payload range is [HeaderSize +
 * ManifestSize, IndexOffset).
 */
struct FArchiveLayout
{
	/// Size of the manifest immediately following the header.
	uint64 ManifestSize = 0;
	/// First byte after the last payload.
	uint64 IndexOffset = 0;
	/// Size of the final JSON index.
	uint64 IndexSize = 0;
};

/** @brief Fixed 64-bit words in file order. Header and section offsets stay
 * identical on all hosts.
 */
enum EHeaderWord : int32
{
	/// UMFMOD signature identifying the archive format.
	Magic,
	/// Wire version, reserved flags and fixed header length.
	VersionAndSize,
	/// Byte position of the first manifest character.
	ManifestOffset,
	/// Encoded length of the manifest section.
	ManifestBytes,
	/// Byte position immediately after the last payload.
	IndexPosition,
	/// Encoded length of the final index.
	IndexBytes,
	/// Total file size recorded by the package writer.
	ArchiveBytes,
	/// Number of 64-bit words in a complete header.
	WordCount,
};
static_assert(WordCount * 8 == HeaderSize);

/// ASCII UMFMOD followed by two zero bytes, stored little endian.
inline constexpr uint64 ArchiveMagic = 0x0000444f4d464d55ull;
/// Version, zero flags and header length packed into the second word.
inline constexpr uint64 HeaderTag = (uint64(HeaderSize) << 32) | WireVersion;

/** @brief Writes the fixed header into a caller-owned buffer after all
 * payloads have been written.
 * @pre Layout contains the sizes of the bounded manifest and index actually
 * serialized.
 * @param Layout Final manifest size, payload boundary and index length.
 * @param Bytes Destination for all fixed-width header words.
 */
inline void EncodeHeader(const FArchiveLayout& Layout, uint8 (&Bytes)[HeaderSize])
{
	const uint64 Words[WordCount] = {ArchiveMagic,
	                                 HeaderTag,
	                                 HeaderSize,
	                                 Layout.ManifestSize,
	                                 Layout.IndexOffset,
	                                 Layout.IndexSize,
	                                 Layout.IndexOffset + Layout.IndexSize};
	for (int32 I = 0; I < HeaderSize; ++I)
	{
		Bytes[I] = static_cast<uint8>(Words[I / 8] >> (8 * (I % 8)));
	}
}

/** @brief Checks all fixed fields and section bounds before allocating
 * either JSON section.
 * @param Bytes Complete fixed-size header read from the archive.
 * @param FileSize Actual archive length used to bound the sections.
 * @param Out Receives decoded section offsets and lengths.
 * @return False for an unsupported version or invalid lengths. Discard Out
 * on failure.
 */
inline bool DecodeHeader(TConstArrayView<uint8> Bytes, uint64 FileSize, FArchiveLayout& Out)
{
	if (Bytes.Num() != HeaderSize || FileSize > MaxArchiveSize)
	{
		return false;
	}
	uint64 Words[WordCount]{};
	for (int32 I = 0; I < HeaderSize; ++I)
	{
		Words[I / 8] |= uint64(Bytes[I]) << (8 * (I % 8));
	}
	Out = {Words[ManifestBytes], Words[IndexPosition], Words[IndexBytes]};
	return Words[Magic] == ArchiveMagic && Words[VersionAndSize] == HeaderTag && Words[ManifestOffset] == HeaderSize &&
	       Words[ArchiveBytes] == FileSize && Out.ManifestSize > 0 && Out.ManifestSize <= MaxManifestSize &&
	       Out.IndexSize > 0 && Out.IndexSize <= MaxIndexSize && Out.IndexOffset >= HeaderSize + Out.ManifestSize &&
	       Out.IndexOffset <= FileSize && Out.IndexSize == FileSize - Out.IndexOffset;
}

/** @brief Validate a path relative to the package's extraction root.
 * @param Path Slash-separated path from the archive index.
 * @return Whether a slash-delimited path is safe to materialize under the
 * package cache on all targets.
 */
inline bool ValidRelativePath(FStringView Path)
{
	if (Path.IsEmpty() || Path.Len() > 512 || Path[0] == '/' || Path.EndsWith(TEXT("/")) || Path.Contains(TEXT("..")) ||
	    Path.Contains(TEXT("\\")) || Path.Contains(TEXT(":")))
	{
		return false;
	}
	for (TCHAR Ch : Path)
	{
		if (Ch < 32 || Ch == 127)
		{
			return false;
		}
	}
	const FString String(Path);
	if (FTCHARToUTF8(*String).Length() > 512 || !FPaths::ValidatePath(String))
	{
		return false;
	}
	TArray<FString> Components;
	String.ParseIntoArray(Components, TEXT("/"), false);
	if (Components.Num() > 32)
	{
		return false;
	}
	for (const FString& Part : Components)
	{
		if (Part.IsEmpty() || Part.EndsWith(TEXT(".")) || FChar::IsWhitespace(Part[0]) ||
		    FChar::IsWhitespace(Part[Part.Len() - 1]))
		{
			return false;
		}
	}
	return true;
}

/** @brief Identify forbidden executable and container entries.
 * @param Path Relative file name from the asset payload.
 * @return True for loose executable payloads and nested packages forbidden
 * inside cooked data.
 */
inline bool IsExecutableOrContainer(const FString& Path)
{
	const FString Type = FPaths::GetExtension(Path).ToLower();
	for (const TCHAR* Forbidden :
	     {TEXT("pak"), TEXT("utoc"), TEXT("ucas"), TEXT("sig"), TEXT("mod"), TEXT("dll"), TEXT("exe"), TEXT("so"),
	      TEXT("dylib"), TEXT("wasm"), TEXT("cwasm"), TEXT("pyd"), TEXT("bundle"), TEXT("uplugin"), TEXT("uproject"),
	      TEXT("bat"), TEXT("cmd"), TEXT("ps1"), TEXT("sh")})
	{
		if (Type == Forbidden)
		{
			return true;
		}
	}
	return FPaths::GetCleanFilename(Path).Contains(TEXT(".so."));
}

/** @brief Validate the generated class path of an asset-backed implementation.
 * @param Path Cooked class reference supplied by the manifest.
 * @param Root Package root that must contain the generated class.
 * @return Whether Path is a canonical cooked generated class under this
 * package's own root.
 */
inline bool IsCookedClassEntry(const FString& Path, const FString& Root)
{
	FString Package, Class;
	return Path.Len() <= 512 && Path.StartsWith(Root, ESearchCase::CaseSensitive) &&
	       Path.Split(TEXT("."), &Package, &Class) && Package.Len() > Root.Len() && ValidRelativePath(Package.Mid(1)) &&
	       FPackageName::IsValidTextForLongPackageName(Package) &&
	       Class.Equals(FPackageName::GetShortName(Package) + TEXT("_C"), ESearchCase::CaseSensitive);
}

/** @brief Read a bounded identifier from a JSON object.
 * @param Object Object that owns the required string field.
 * @param Key Field name to look up.
 * @param Out Receives the field text on success.
 * @return Whether a required identifier is a bounded JSON string without
 * control characters or outer whitespace.
 */
inline bool ReadToken(const FJsonObject& Object, const TCHAR* Key, FString& Out)
{
	if (!Object.HasTypedField<EJson::String>(Key) || !Object.TryGetStringField(Key, Out) || Out.IsEmpty() ||
	    Out.Len() > 1024 || Out.TrimStartAndEnd().Len() != Out.Len())
	{
		return false;
	}
	for (TCHAR Ch : Out)
	{
		if (Ch < 32 || Ch == 127)
		{
			return false;
		}
	}
	return true;
}

/** @brief Read the common game identity from a package manifest.
 * @param Manifest Parsed package metadata.
 * @param Out Receives a borrowed pointer to the game identity object.
 * @return Whether the manifest carries exactly the game identity shared by
 * all payloads.
 */
inline bool ReadGameIdentity(const FJsonObject& Manifest, const TSharedPtr<FJsonObject>*& Out)
{
	if (!Manifest.TryGetObjectField(TEXT("game"), Out) || !*Out ||
	    (*Out)->Values.Num() != UE_ARRAY_COUNT(GameIdentityFields))
	{
		return false;
	}
	FString Value;
	for (const TCHAR* Field : GameIdentityFields)
	{
		if (!ReadToken(**Out, Field, Value))
		{
			return false;
		}
	}
	return true;
}

/** @brief Check whether the extension declarations need cooked content.
 * @param Manifest Package metadata whose extension entries are inspected.
 * @return Whether the extensions can run without any cooked package root.
 */
inline bool HasOnlyLogicalExtensions(const FJsonObject& Manifest)
{
	const TSharedPtr<FJsonObject>* Extensions = nullptr;
	if (!Manifest.TryGetObjectField(TEXT("extensions"), Extensions) || !*Extensions)
	{
		return !Manifest.HasField(TEXT("extensions"));
	}
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if ((*Extensions)->HasField(TEXT("patches")) &&
	    (!(*Extensions)->TryGetArrayField(TEXT("patches"), Entries) || !Entries->IsEmpty()))
	{
		return false;
	}
	if (!(*Extensions)->TryGetArrayField(TEXT("content"), Entries))
	{
		return !(*Extensions)->HasField(TEXT("content"));
	}
	for (const auto& Value : *Entries)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FString Action;
		if (!Value || !Value->TryGetObject(Item) || !*Item || (*Item)->HasField(TEXT("asset")) ||
		    !ReadToken(**Item, TEXT("action"), Action) || Action != TEXT("disable"))
		{
			return false;
		}
	}
	return true;
}

/** @brief Validate callback identities within one implementation.
 * @param Implementation Class record that declares the callback list.
 * @return Whether all automatic callback triples are well formed and
 * distinct within one class.
 */
inline bool ValidCallbacks(const FJsonObject& Implementation)
{
	const TArray<TSharedPtr<FJsonValue>>* Callbacks = nullptr;
	if (!Implementation.TryGetArrayField(TEXT("callbacks"), Callbacks) || Callbacks->Num() > MaxCallbacks)
	{
		return false;
	}
	TSet<FString> Seen;
	for (const auto& Value : *Callbacks)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString Operation, Signature, Stage;
		if (!Value || !Value->TryGetObject(Object) || !*Object || (*Object)->Values.Num() != 3 ||
		    !ReadToken(**Object, TEXT("operationId"), Operation) ||
		    !ReadToken(**Object, TEXT("signatureId"), Signature) || !ReadToken(**Object, TEXT("stage"), Stage))
		{
			return false;
		}
		const bool bHook = Operation.StartsWith(TEXT("hook/"), ESearchCase::CaseSensitive);
		const bool bEvent = Operation.StartsWith(TEXT("event/"), ESearchCase::CaseSensitive);
		const bool bHookStage = Stage.Equals(TEXT("Pre"), ESearchCase::CaseSensitive) ||
		                        Stage.Equals(TEXT("On"), ESearchCase::CaseSensitive) ||
		                        Stage.Equals(TEXT("Post"), ESearchCase::CaseSensitive);
		if (bHook    ? !bHookStage
		    : bEvent ? !Stage.Equals(TEXT("Event"), ESearchCase::CaseSensitive)
		             : !Stage.Equals(TEXT("Lifecycle"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		// Tokens cannot contain a newline, so the three parts cannot collide through concatenation.
		const FString Key = Operation + TEXT("\n") + Signature + TEXT("\n") + Stage;
		if (Seen.Contains(Key))
		{
			return false;
		}
		Seen.Add(Key);
	}
	return true;
}

/** @brief Links a manifest to the file index without looking up or starting
 * a backend.
 */
struct FProgramLayout
{
	/// Canonical spelling by ID. Folded collisions are rejected before indexing.
	TMap<FString, FString> FileExecutors;
	/// True for either type of asset payload, including data-only Mods.
	bool bContent = false;
	/// Host content contract bound to both portable sections.
	FString ContractDigest;
	/// Optional v1 asset bindings shared by all script executors.
	FAssetReferences AssetReferences;

	/** @brief Distinguish portable content from a fixed cook.
	 * @return True for a validated portable content declaration.
	 */
	bool IsPortable() const
	{
		return !ContractDigest.IsEmpty();
	}
};

/// A validated, in-memory program entry. Its path is local to the executor.
struct FProgramFileDesc
{
	/// Exact execution backend declared by the owning class.
	FString ExecutorId;
	/// Portable relative path, never passed to the native module loader.
	FString Path;
	/// Bytes in the archive, bounded by MaxProgramBytes.
	uint32 Size = 0;
	/// Lowercase SHA-256 digest of this file.
	FString Digest;
};

/** @brief Validate canonical SHA-256 text in the shared wire format.
 * @param Value Text from a manifest or payload descriptor.
 * @return True for exactly 64 lowercase hexadecimal digits.
 */
inline bool IsPayloadDigest(FStringView Value)
{
	if (Value.Len() != 64)
	{
		return false;
	}
	for (const TCHAR Ch : Value)
	{
		if (!(Ch >= '0' && Ch <= '9') && !(Ch >= 'a' && Ch <= 'f'))
		{
			return false;
		}
	}
	return true;
}

/** @brief Read the optional asset declaration in a v1 manifest.
 * @param Manifest Package manifest shared by all executors.
 * @param Layout Program layout initialized by ReadPrograms.
 * @return False for mixed formats or an unknown content contract.
 */
inline bool ReadContentDeclaration(const FJsonObject& Manifest, FProgramLayout& Layout)
{
	const bool bTarget = Manifest.HasField(TEXT("target"));
	const bool bPortable = Manifest.HasField(TEXT("portableContent"));
	Layout.bContent = bTarget || bPortable;
	if (!bPortable)
	{
		return !bTarget || Manifest.HasTypedField<EJson::Object>(TEXT("target"));
	}
	const TSharedPtr<FJsonObject>* Content = nullptr;
	double Revision = 0;
	return !bTarget && Manifest.TryGetObjectField(TEXT("portableContent"), Content) && *Content &&
	       (*Content)->Values.Num() == 2 && (*Content)->HasTypedField<EJson::Number>(TEXT("version")) &&
	       (*Content)->TryGetNumberField(TEXT("version"), Revision) && Revision == PortableVersion &&
	       ReadToken(**Content, TEXT("contractSha256"), Layout.ContractDigest) &&
	       IsPayloadDigest(Layout.ContractDigest);
}

/** @brief Read optional script bindings without loading or enumerating
 * assets.
 * @param Manifest Package manifest from the writer or archive.
 * @param Root Private content root of this Mod.
 * @param Layout Receives normalized references for the selected content.
 * @return True for valid bindings or an archive without script assets.
 */
inline bool ReadAssetReferences(const FJsonObject& Manifest, const FString& Root, FProgramLayout& Layout)
{
	if (!Manifest.HasField(TEXT("assetReferences")))
	{
		return true;
	}
	const TSharedPtr<FJsonObject>* Table = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	double Version = 0;
	if (!Layout.bContent || !Manifest.TryGetObjectField(TEXT("assetReferences"), Table) || !*Table ||
	    !(*Table)->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
	    !(*Table)->TryGetArrayField(TEXT("entries"), Items) || Items->IsEmpty() || Items->Num() > 4096)
	{
		return false;
	}
	for (const auto& Value : *Items)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		FAssetReference Ref;
		if (!Value || !Value->TryGetObject(Entry) || !*Entry || !ReadToken(**Entry, TEXT("source"), Ref.Source) ||
		    !ReadToken(**Entry, TEXT("type"), Ref.Type) || !ReadToken(**Entry, TEXT("path"), Ref.Path) ||
		    !(*Entry)->TryGetStringField(TEXT("owner"), Ref.Owner) ||
		    !(*Entry)->TryGetBoolField(TEXT("class"), Ref.bClass) ||
		    !(*Entry)->TryGetBoolField(TEXT("soft"), Ref.bSoft) ||
		    !Ref.Path.StartsWith(Root, ESearchCase::CaseSensitive) || Ref.Path.Contains(TEXT(":")) ||
		    !FPackageName::IsValidObjectPath(TEXT("/Game/") + Ref.Path.Mid(Root.Len())) ||
		    !Layout.AssetReferences.Add(MoveTemp(Ref)))
		{
			return false;
		}
	}
	return true;
}

/** @brief Check the class schema shared by readers, publishers and writers.
 * @param Manifest Package manifest, independent of installed executors.
 * @param Layout Receives the required file owners and content flag on
 * success.
 * @return False for malformed or conflicting identities and unowned
 * content.
 */
inline bool ReadPrograms(const FJsonObject& Manifest, FProgramLayout& Layout)
{
	Layout = {};
	const TArray<TSharedPtr<FJsonValue>>* Classes = nullptr;
	FString Root;
	if (!ReadToken(Manifest, TEXT("packageRoot"), Root) || !ReadContentDeclaration(Manifest, Layout) ||
	    !ReadAssetReferences(Manifest, Root, Layout) || !Manifest.TryGetArrayField(TEXT("implementations"), Classes) ||
	    Classes->Num() > MaxImplementations ||
	    (!Classes->IsEmpty() && !Manifest.HasTypedField<EJson::Object>(TEXT("extensions"))))
	{
		return false;
	}
	TSet<FString> Ids, Entries;
	for (const auto& Value : *Classes)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FString Id, Parent, Scope, Executor, Entry;
		if (!Value || !Value->TryGetObject(Item) || !*Item || (*Item)->Values.Num() != 6 ||
		    !ReadToken(**Item, TEXT("classId"), Id) || !ReadToken(**Item, TEXT("parentTypeId"), Parent) ||
		    Parent.Len() >= NAME_SIZE || !ReadToken(**Item, TEXT("scope"), Scope) ||
		    !ReadToken(**Item, TEXT("executorId"), Executor) || Executor.Len() >= NAME_SIZE ||
		    !ReadToken(**Item, TEXT("entry"), Entry) || !ValidCallbacks(**Item) || Ids.Contains(Id) ||
		    (!Scope.Equals(TEXT("GameInstance"), ESearchCase::CaseSensitive) &&
		     !Scope.Equals(TEXT("World"), ESearchCase::CaseSensitive)))
		{
			return false;
		}
		Ids.Add(Id);
		const FString Key = Executor + TEXT("\n") + Entry;
		if (Entries.Contains(Key))
		{
			return false;
		}
		Entries.Add(Key);
		// Absolute paths name cooked classes. All other entries are local to an executor's files.
		if (Entry.StartsWith(TEXT("/")))
		{
			if (!Layout.bContent || !IsCookedClassEntry(Entry, Root))
			{
				return false;
			}
		}
		else
		{
			const FString& Exact = Layout.FileExecutors.FindOrAdd(Executor, Executor);
			if (!Exact.Equals(Executor, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
	}
	return Layout.bContent || (!Layout.FileExecutors.IsEmpty() && HasOnlyLogicalExtensions(Manifest));
}

/** @brief Check a portable content entry before reading its bytes.
 * @param Value One descriptor from the ordered payload index.
 * @param ExpectedPath Fixed path for this position in the archive.
 * @return True for a complete and bounded descriptor at the given path.
 */
inline bool ValidPortableEntry(const TSharedPtr<FJsonValue>& Value, const TCHAR* ExpectedPath)
{
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	FString Path, Digest;
	double Size = 0;
	return Value && Value->TryGetObject(Entry) && *Entry && (*Entry)->Values.Num() == 3 &&
	       ReadToken(**Entry, TEXT("path"), Path) && Path.Equals(ExpectedPath, ESearchCase::CaseSensitive) &&
	       ReadToken(**Entry, TEXT("sha256"), Digest) && IsPayloadDigest(Digest) &&
	       (*Entry)->HasTypedField<EJson::Number>(TEXT("size")) && (*Entry)->TryGetNumberField(TEXT("size"), Size) &&
	       Size > 0 && Size <= MaxPortableSectionBytes && int32(Size) == Size;
}

/** @brief Validate file ownership, lengths, hashes and paths before
 * consuming bytes.
 * @param Layout Validated declaration layout from ReadPrograms.
 * @param Index Payload index containing a programs array even for pure
 * content.
 * @param Out Receives files in physical order. Discard on failure.
 * @return True when the manifest and index agree and all files fit the
 * shared budget.
 */
inline bool ReadProgramIndex(const FProgramLayout& Layout, const FJsonObject& Index, TArray<FProgramFileDesc>& Out)
{
	Out.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
	if (Index.Values.Num() != 2 + int32(Layout.bContent) ||
	    !Index.HasTypedField<EJson::String>(TEXT("manifestSha256")) ||
	    !Index.TryGetArrayField(TEXT("programs"), Files) || Files->Num() > MaxEntries ||
	    (Layout.bContent && (!Index.TryGetArrayField(TEXT("entries"), Content) || Content->IsEmpty() ||
	                         Content->Num() > MaxEntries - Files->Num())))
	{
		return false;
	}
	if (Layout.IsPortable() && (!Content || Content->Num() != 2 || !ValidPortableEntry((*Content)[0], SourcePath) ||
	                            !ValidPortableEntry((*Content)[1], PortablePath)))
	{
		return false;
	}
	TSet<FString> Seen, Owners;
	uint32 Remaining = MaxProgramBytes;
	for (const auto& Value : *Files)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FProgramFileDesc File;
		double Size = 0;
		if (!Value || !Value->TryGetObject(Item) || !*Item || (*Item)->Values.Num() != 4 ||
		    !ReadToken(**Item, TEXT("executorId"), File.ExecutorId) || !ReadToken(**Item, TEXT("path"), File.Path) ||
		    !ValidRelativePath(File.Path) || !ReadToken(**Item, TEXT("sha256"), File.Digest) ||
		    !IsPayloadDigest(File.Digest) || !(*Item)->HasTypedField<EJson::Number>(TEXT("size")) ||
		    !(*Item)->TryGetNumberField(TEXT("size"), Size) || !(Size > 0 && Size <= Remaining) || uint32(Size) != Size)
		{
			return false;
		}
		const FString* Owner = Layout.FileExecutors.Find(File.ExecutorId);
		const FString Key = File.ExecutorId + TEXT("\n") + File.Path.ToLower();
		if (!Owner || !Owner->Equals(File.ExecutorId, ESearchCase::CaseSensitive) || Seen.Contains(Key))
		{
			return false;
		}
		Seen.Add(Key);
		Owners.Add(File.ExecutorId);
		File.Size = uint32(Size);
		Remaining -= File.Size;
		Out.Add(MoveTemp(File));
	}
	return Owners.Num() == Layout.FileExecutors.Num();
}
} // namespace Mod::PackageWire
