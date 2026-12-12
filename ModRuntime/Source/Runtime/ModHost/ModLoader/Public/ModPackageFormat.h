// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageFormat.h
 * @brief ModLoader archive protocol shared with the installed author SDK.
 * @details Both versions start with a manifest and optional WASM.
 * Version 7 optionally carries one target cook. Version 8 carries L0 and
 * L1 in that order. The trailing index covers the payload range exactly.
 */
#pragma once

#include "CoreMinimal.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformProperties.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ModPortableContent.h"
#include "Serialization/JsonSerializer.h"

/// Wire constraints shared by authoring, publishing and admission.
namespace Mod::PackageWire
{
/// Program-only archives and existing single-target cooked archives.
inline constexpr uint8 LegacyWireVersion = 7;
/// Archives with portable assets and an optional program.
inline constexpr uint8 WireVersion = 8;
/// Fixed little-endian header including the eight-byte magic.
inline constexpr int32 HeaderSize = 56;
/// Maximum archive length in bytes, including both JSON sections.
inline constexpr int64 MaxArchiveSize = 64ll * 1024 * 1024 * 1024;
/// Maximum UTF-8 length of the shared manifest.
inline constexpr int32 MaxManifestSize = 1024 * 1024;
/// Maximum UTF-8 length of the payload index.
inline constexpr int32 MaxIndexSize = 64 * 1024 * 1024;
/// V8 indexes only describe two fixed sections and optional WASM.
inline constexpr int32 MaxPortableIndexSize = 64 * 1024;
/// Maximum shared program length in bytes.
inline constexpr int32 MaxWasmSize = 64 * 1024 * 1024;
/// Maximum number of payloads across the whole archive.
inline constexpr int32 MaxEntries = 65536;
/// Maximum number of container sets in one package.
inline constexpr int32 MaxContainers = 128;
/// Bound on concrete class records, shared across executors.
inline constexpr int32 MaxImplementations = 1024;
/// Limit per implementation, independent of the number of siblings.
inline constexpr int32 MaxCallbacks = 1024;
/// Canonical program entry in either wire version.
inline constexpr TCHAR WasmPath[] = TEXT("Code/Main.wasm");
/// First v8 section containing the complete migrated source inventory.
inline constexpr TCHAR SourcePath[] = TEXT("Content/SourceContent.bin");
/// Second v8 section containing the relocatable package graph.
inline constexpr TCHAR PortablePath[] = TEXT("Content/PortableContent.bin");
/// Platform-independent game identity required for every package.
inline constexpr const TCHAR* GameIdentityFields[] = {TEXT("gameProjectId"), TEXT("baseReleaseVersion"),
                                                      TEXT("sdkVersion")};

/// UE target accepted by the runtime and the legacy cook decoder.
struct FModCookTarget
{
	/// UBT platform used by the game release.
	const TCHAR* Platform;
	/// Architecture of the game executable.
	const TCHAR* Architecture;
	/// UE cook name, including a texture format where needed.
	const TCHAR* CookPlatform;

	/** @brief Formats the target for diagnostics.
	 * @return Canonical platform and architecture joined by a slash.
	 */
	FString Name() const
	{
		return FString::Printf(TEXT("%s/%s"), Platform, Architecture);
	}
};

/// One entry per supported platform and architecture.
inline constexpr FModCookTarget SupportedCookTargets[] = {
#include "ModPackageTargets.inl"
};

/** @brief Identifies the current game or editor process architecture.
 * @return Wire spelling, or an empty string for unsupported CPUs.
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

/** @brief Resolves the running game or editor from the target catalog.
 * @return Static target record or nullptr on unsupported hosts.
 */
inline const FModCookTarget* FindHostTarget()
{
	// Client and server variants inherit the platform's ini family.
	const FString Platform = ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName());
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

/** @brief Forms the relative content directory for native containers.
 * @param ProjectName Validated author project name.
 * @param PluginName Plugin name derived from the canonical Mod GUID.
 * @return Directory with a trailing slash.
 */
inline FString ModContentRoot(const FString& ProjectName, const FString& PluginName)
{
	return ProjectName + TEXT("/Plugins/") + PluginName + TEXT("/Content/");
}

/// Decoded header. Payloads start after the manifest and end at the index.
struct FArchiveLayout
{
	/// Size of the manifest immediately following the header.
	uint64 ManifestSize = 0;
	/// First byte after the last payload.
	uint64 IndexOffset = 0;
	/// Size of the final JSON index.
	uint64 IndexSize = 0;
	/// Required manifest schema version.
	uint8 Version = 0;
};

/// Fixed 64-bit words in file order. All supported targets use LE.
enum EHeaderWord : int32
{
	Magic,          ///< Archive identifier.
	VersionAndSize, ///< Schema, flags and size.
	ManifestOffset, ///< First manifest byte.
	ManifestBytes,  ///< Manifest length.
	IndexPosition,  ///< End of payload bytes.
	IndexBytes,     ///< Index length.
	ArchiveBytes,   ///< Exact archive size.
	WordCount       ///< Total word count.
};
static_assert(WordCount * 8 == HeaderSize);

/// ASCII UMFMOD followed by two zero bytes, stored little endian.
inline constexpr uint64 ArchiveMagic = 0x0000444f4d464d55ull;
/// Fixed header length in the high word. All reserved bits must be zero.
inline constexpr uint64 HeaderSizeTag = uint64(HeaderSize) << 32;

/** @brief Writes the fixed header after the payloads have been written.
 * @param Layout Version and exact sizes and offsets of serialized data.
 * @param Bytes Caller-owned header buffer, completely overwritten.
 * @pre The author writer has bounded and validated the archive layout.
 */
inline void EncodeHeader(const FArchiveLayout& Layout, uint8 (&Bytes)[HeaderSize])
{
	const uint64 Words[WordCount] = {
	    ArchiveMagic,     HeaderSizeTag | Layout.Version,       HeaderSize, Layout.ManifestSize, Layout.IndexOffset,
	    Layout.IndexSize, Layout.IndexOffset + Layout.IndexSize};
	for (int32 I = 0; I < HeaderSize; ++I)
	{
		Bytes[I] = static_cast<uint8>(Words[I / 8] >> (8 * (I % 8)));
	}
}

/** @brief Checks the fixed fields before allocating either JSON section.
 * @param Bytes Entire fixed-width header.
 * @param FileSize Actual archive size in bytes.
 * @param Out Layout to use only if the header is valid.
 * @return False for unsupported versions, flags or invalid ranges.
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
	Out = {Words[ManifestBytes], Words[IndexPosition], Words[IndexBytes], static_cast<uint8>(Words[VersionAndSize])};
	const uint64 IndexLimit = Out.Version == WireVersion ? MaxPortableIndexSize : MaxIndexSize;
	return Words[Magic] == ArchiveMagic && (Out.Version == WireVersion || Out.Version == LegacyWireVersion) &&
	       Words[VersionAndSize] == (HeaderSizeTag | Out.Version) && Words[ManifestOffset] == HeaderSize &&
	       Words[ArchiveBytes] == FileSize && Out.ManifestSize > 0 && Out.ManifestSize <= MaxManifestSize &&
	       Out.IndexSize > 0 && Out.IndexSize <= IndexLimit && Out.IndexOffset >= HeaderSize + Out.ManifestSize &&
	       Out.IndexOffset <= FileSize && Out.IndexSize == FileSize - Out.IndexOffset;
}

/** @brief Checks WASM framing. ModWASM checks the program ABI.
 * @param Bytes Entire program.
 * @return True for a bounded core WASM binary with standard version.
 */
inline bool IsWasm(TConstArrayView<uint8> Bytes)
{
	constexpr uint8 Prefix[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
	return Bytes.Num() >= 8 && Bytes.Num() <= MaxWasmSize && FMemory::Memcmp(Bytes.GetData(), Prefix, 8) == 0;
}

/** @brief Checks archive path syntax before cache resolution.
 * @param Path Slash-delimited path relative to the staging root.
 * @return True when character, byte and component bounds hold.
 */
inline bool ValidRelativePath(FStringView Path)
{
	return ModContent::IsSafePath(FString(Path));
}

/** @brief Classifies forbidden nested payloads.
 * @param Path Path inside a native container.
 * @return True for executables, nested packages and build metadata.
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

/** @brief Checks generated class entry syntax.
 * @param Path Class object path from the manifest.
 * @param Root Canonical GUID-based package root with trailing slash.
 * @return True for a generated class under this package root.
 */
inline bool IsBlueprintEntry(const FString& Path, const FString& Root)
{
	FString Package, Class;
	return Path.Len() <= 512 && Path.StartsWith(Root, ESearchCase::CaseSensitive) &&
	       Path.Split(TEXT("."), &Package, &Class) && Package.Len() > Root.Len() && ValidRelativePath(Package.Mid(1)) &&
	       FPackageName::IsValidTextForLongPackageName(Package) &&
	       Class.Equals(FPackageName::GetShortName(Package) + TEXT("_C"), ESearchCase::CaseSensitive);
}

/** @brief Decodes a bounded metadata object without ambiguous keys.
 * @param Bytes Exact UTF-8 section, already bounded by the caller.
 * @param OutObject Parsed document, valid only on success.
 * @validation Checks encoding, nesting and field uniqueness before
 * handing the text to the JSON object serializer.
 * @return False for malformed or ambiguous JSON.
 */
inline bool ReadMetadataObject(TConstArrayView<uint8> Bytes, TSharedPtr<FJsonObject>& OutObject)
{
	if (Bytes.IsEmpty() || Bytes.Contains(0))
	{
		return false;
	}
	const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FTCHARToUTF8 RoundTrip(Decoded.Get(), Decoded.Length());
	if (RoundTrip.Length() != Bytes.Num() || FMemory::Memcmp(RoundTrip.Get(), Bytes.GetData(), Bytes.Num()) != 0)
	{
		return false;
	}
	const FString Text(Decoded.Length(), Decoded.Get());
	// The JSON serializer otherwise overwrites repeated keys. Keep a set
	// for each object on the stack and no key set for array elements.
	auto Reader = TJsonReaderFactory<>::Create(Text);
	TArray<TOptional<TSet<FString>>> Fields;
	// Count structural tokens as well as values. Each valid legacy entry
	// needs five tokens and an index can carry at most MaxEntries entries.
	int32 RemainingTokens = MaxEntries * 8;
	EJsonNotation Notation;
	while (Reader->ReadNext(Notation))
	{
		if (--RemainingTokens < 0 || Notation == EJsonNotation::Error)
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
		if (!Fields.IsEmpty() && Fields.Last().IsSet())
		{
			const FString Key(Reader->GetIdentifier());
			auto& ObjectKeys = Fields.Last().GetValue();
			if (Key.IsEmpty() || ObjectKeys.Contains(Key))
			{
				return false;
			}
			ObjectKeys.Add(Key);
		}
		if (Notation == EJsonNotation::ObjectStart || Notation == EJsonNotation::ArrayStart)
		{
			if (Fields.Num() >= 32)
			{
				return false;
			}
			auto& Parent = Fields.AddDefaulted_GetRef();
			if (Notation == EJsonNotation::ObjectStart)
			{
				Parent.Emplace();
			}
		}
	}
	return Fields.IsEmpty() && Reader->GetErrorMessage().IsEmpty() &&
	       FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), OutObject) && OutObject.IsValid();
}

/** @brief Reads a required nonempty token from JSON.
 * @param Object Object containing the field.
 * @param Key Required field name.
 * @param Out String to use only on success.
 * @return False for oversized, padded or control-bearing strings.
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

/** @brief Validates the platform-independent game identity.
 * @param Manifest Parsed package manifest.
 * @param Out Borrows the game object from Manifest on success.
 * @return True for exactly the required identity fields.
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

/** @brief Checks the declared SDK wire protocol.
 * @param Manifest Parsed package manifest.
 * @return True for a well-formed program. ModWASM checks ABI support.
 */
inline bool ValidWasmProgram(const FJsonObject& Manifest)
{
	const TSharedPtr<FJsonObject>* Program = nullptr;
	FString Target, Module;
	double Version = 0;
	return Manifest.TryGetObjectField(TEXT("wasmProgram"), Program) && *Program && (*Program)->Values.Num() == 3 &&
	       ReadToken(**Program, TEXT("target"), Target) && Target.Equals(TEXT("wasm32"), ESearchCase::CaseSensitive) &&
	       ReadToken(**Program, TEXT("module"), Module) &&
	       (*Program)->HasTypedField<EJson::Number>(TEXT("abiVersion")) &&
	       (*Program)->TryGetNumberField(TEXT("abiVersion"), Version) && Version > 0 && Version <= MAX_uint32 &&
	       Version == static_cast<uint32>(Version);
}

/** @brief Checks for extension operations requiring UE assets.
 * @param Manifest Parsed package manifest.
 * @return True when all extensions can run without a package root.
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

/** @brief Validates automatic callback triples for one class.
 * @param Implementation Class declaration in the manifest.
 * @return True for well-formed, distinct callback triples.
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

/// Payload declarations validated against one archive header.
struct FArchivePrograms
{
	/// The optional program precedes all content entries.
	bool bWasm = false;
	/// Only v7 can carry native containers from a single cook.
	bool bCooked = false;
	/// Lowercase host contract digest. Empty for all v7 archives.
	FString ContractDigest;

	/** @brief Determines whether the package requires UE assets.
	 * @return True for a v7 target or a v8 content pair.
	 */
	bool HasContent() const
	{
		return bCooked || !ContractDigest.IsEmpty();
	}
};

/** @brief Checks the exact hexadecimal spelling used by the archive.
 * @param Value Digest text.
 * @param bLowercase True to require the canonical v8 spelling.
 * @return Whether Value is a SHA-256 digest in the selected format.
 */
inline bool IsArchiveDigest(FStringView Value, bool bLowercase)
{
	if (Value.Len() != 64)
	{
		return false;
	}
	for (const TCHAR Ch : Value)
	{
		if (!(Ch >= '0' && Ch <= '9') && !(Ch >= 'a' && Ch <= 'f') && (bLowercase || !(Ch >= 'A' && Ch <= 'F')))
		{
			return false;
		}
	}
	return true;
}

/** @brief Checks mutually exclusive content declarations.
 * @param Manifest Parsed package manifest.
 * @param Version Expected wire version.
 * @param Out Declared content kind and digest, valid on success.
 * @return True for a v7 optional cook or the required v8 L0/L1 pair.
 */
inline bool ReadContentDeclaration(const FJsonObject& Manifest, uint8 Version, FArchivePrograms& Out)
{
	Out.bCooked = Manifest.HasField(TEXT("target"));
	Out.ContractDigest.Reset();
	if (Version == LegacyWireVersion)
	{
		return !Manifest.HasField(TEXT("portableContent")) &&
		       (!Out.bCooked || Manifest.HasTypedField<EJson::Object>(TEXT("target")));
	}
	const TSharedPtr<FJsonObject>* Content = nullptr;
	double Revision = 0;
	return Version == WireVersion && !Out.bCooked && Manifest.TryGetObjectField(TEXT("portableContent"), Content) &&
	       *Content && (*Content)->Values.Num() == 2 && (*Content)->HasTypedField<EJson::Number>(TEXT("version")) &&
	       (*Content)->TryGetNumberField(TEXT("version"), Revision) && Revision == ModContent::ContentVersion &&
	       ReadToken(**Content, TEXT("contractSha256"), Out.ContractDigest) &&
	       IsArchiveDigest(Out.ContractDigest, true);
}

/** @brief Validates class declarations and payload combinations.
 * @param Manifest Parsed package manifest.
 * @param Version Header version or the author's chosen output version.
 * @param Out Required payloads, valid only on success.
 * @return False on inconsistent declarations, duplicate class identities
 * or invalid callbacks.
 */
inline bool ReadPrograms(const FJsonObject& Manifest, uint8 Version, FArchivePrograms& Out)
{
	const TArray<TSharedPtr<FJsonValue>>* Classes = nullptr;
	FString Root;
	double Schema = 0;
	if (!Manifest.HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
	    !Manifest.TryGetNumberField(TEXT("schemaVersion"), Schema) || Schema != Version ||
	    !ReadContentDeclaration(Manifest, Version, Out) || !ReadToken(Manifest, TEXT("packageRoot"), Root) ||
	    !Manifest.TryGetArrayField(TEXT("implementations"), Classes) || Classes->Num() > MaxImplementations ||
	    (!Classes->IsEmpty() && !Manifest.HasTypedField<EJson::Object>(TEXT("extensions"))))
	{
		return false;
	}
	Out.bWasm = false;
	TSet<FString> Ids;
	for (const auto& Value : *Classes)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FString Id, Parent, Scope, Kind, Entry;
		if (!Value || !Value->TryGetObject(Item) || !*Item || (*Item)->Values.Num() != 6 ||
		    !ReadToken(**Item, TEXT("classId"), Id) || !ReadToken(**Item, TEXT("parentTypeId"), Parent) ||
		    Parent.Len() >= NAME_SIZE || !ReadToken(**Item, TEXT("scope"), Scope) ||
		    !ReadToken(**Item, TEXT("executorKind"), Kind) || !ReadToken(**Item, TEXT("entry"), Entry) ||
		    !ValidCallbacks(**Item) || Ids.Contains(Id) ||
		    (!Scope.Equals(TEXT("GameInstance"), ESearchCase::CaseSensitive) &&
		     !Scope.Equals(TEXT("World"), ESearchCase::CaseSensitive)))
		{
			return false;
		}
		Ids.Add(Id);
		if (Kind.Equals(TEXT("Wasm"), ESearchCase::CaseSensitive))
		{
			Out.bWasm = true;
		}
		else if (!Kind.Equals(TEXT("Blueprint"), ESearchCase::CaseSensitive) || !Out.HasContent() ||
		         !IsBlueprintEntry(Entry, Root))
		{
			return false;
		}
	}
	return Manifest.Values.Num() ==
	           9 + int32(Manifest.HasField(TEXT("extensions"))) + int32(Out.bWasm) + int32(Out.HasContent()) &&
	       (Out.bWasm || Out.HasContent()) && (Out.HasContent() || HasOnlyLogicalExtensions(Manifest)) &&
	       (Out.bWasm ? ValidWasmProgram(Manifest) : !Manifest.HasField(TEXT("wasmProgram")));
}

/// A nonempty range in the physical archive. All offsets are implicit.
struct FModPayloadEntry
{
	/// Path in the index, validated for its payload class.
	FString Path;
	/// SHA-256 over this exact byte range.
	FString Digest;
	/// Offset from the first byte of the archive.
	uint64 Offset = 0;
	/// Number of bytes preceding the next entry or index.
	uint64 Size = 0;
};

/// Resolved payload ranges. Readers still verify all content hashes.
struct FArchiveIndex
{
	/// Optional program. A zero size denotes absence.
	FModPayloadEntry Wasm;
	/// Legacy containers or the ordered source and portable pair.
	TArray<FModPayloadEntry> Content;
};

/** @brief Consumes a single descriptor from a contiguous byte range.
 * @param Object Parsed path, size and digest descriptor.
 * @param Layout Validated archive layout.
 * @param Offset Input position, advanced by the entry size on success.
 * @param Entry Range to use only on success.
 * @return True for a bounded nonempty entry with a valid path and hash.
 */
inline bool ReadArchiveEntry(const FJsonObject& Object, const FArchiveLayout& Layout, uint64& Offset,
                             FModPayloadEntry& Entry)
{
	double Number = 0;
	if (Object.Values.Num() != 3 || !ReadToken(Object, TEXT("path"), Entry.Path) || !ValidRelativePath(Entry.Path) ||
	    !ReadToken(Object, TEXT("sha256"), Entry.Digest) ||
	    !IsArchiveDigest(Entry.Digest, Layout.Version == WireVersion) ||
	    !Object.HasTypedField<EJson::Number>(TEXT("size")) || !Object.TryGetNumberField(TEXT("size"), Number) ||
	    !FMath::IsFinite(Number) || Number < 1 || Offset > Layout.IndexOffset ||
	    Number > static_cast<double>(Layout.IndexOffset - Offset) || Number != static_cast<uint64>(Number))
	{
		return false;
	}
	Entry.Offset = Offset;
	Entry.Size = static_cast<uint64>(Number);
	Offset += Entry.Size;
	return true;
}

/** @brief Resolves the complete archive payload region in file order.
 * @param Index Parsed JSON index.
 * @param Layout Header checked by DecodeHeader.
 * @param Programs Manifest declarations checked by ReadPrograms.
 * @param Out Resolved ranges, usable only on success.
 * @validation Checks entry types, ordering, bounds and exact coverage.
 * @return False on missing, overlapping or undeclared payload bytes.
 * @note Legacy pairing and backend checks belong to ModLoader.
 */
inline bool ReadPayloadIndex(const FJsonObject& Index, const FArchiveLayout& Layout, const FArchivePrograms& Programs,
                             FArchiveIndex& Out)
{
	if (Index.Values.Num() != 1 + int32(Programs.bWasm) + int32(Programs.HasContent()) ||
	    !Index.HasTypedField<EJson::String>(TEXT("manifestSha256")) || Index.HasField(TEXT("wasm")) != Programs.bWasm ||
	    Index.HasField(TEXT("entries")) != Programs.HasContent())
	{
		return false;
	}
	Out = {};
	uint64 Offset = HeaderSize + Layout.ManifestSize;
	if (Programs.bWasm)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Index.TryGetObjectField(TEXT("wasm"), Object) || !*Object ||
		    !ReadArchiveEntry(**Object, Layout, Offset, Out.Wasm) ||
		    !Out.Wasm.Path.Equals(WasmPath, ESearchCase::CaseSensitive) || Out.Wasm.Size < 8 ||
		    Out.Wasm.Size > MaxWasmSize)
		{
			return false;
		}
	}
	if (!Programs.HasContent())
	{
		return Offset == Layout.IndexOffset;
	}
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Index.TryGetArrayField(TEXT("entries"), Values) || Values->IsEmpty() ||
	    Values->Num() > MaxEntries - int32(Programs.bWasm) || (!Programs.bCooked && Values->Num() != 2))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FModPayloadEntry Entry;
		if (!Value || !Value->TryGetObject(Object) || !*Object || !ReadArchiveEntry(**Object, Layout, Offset, Entry))
		{
			return false;
		}
		if (Programs.bCooked)
		{
			if (!Out.Content.IsEmpty() && Out.Content.Last().Path.Compare(Entry.Path, ESearchCase::CaseSensitive) >= 0)
			{
				return false;
			}
		}
		else if (Entry.Size > ModContent::MaxSectionSize ||
		         !Entry.Path.Equals(Out.Content.IsEmpty() ? SourcePath : PortablePath, ESearchCase::CaseSensitive))
		{
			return false;
		}
		Out.Content.Add(MoveTemp(Entry));
	}
	return Offset == Layout.IndexOffset;
}
} // namespace Mod::PackageWire
