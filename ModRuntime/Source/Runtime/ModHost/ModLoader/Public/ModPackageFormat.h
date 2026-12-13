// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageFormat.h
 * @brief UMFMOD v7 envelope shared verbatim by the host and the installed author Editor.
 * @details Payload order is manifest, optional WASM, optional single-target containers, then index.
 * The index declares lengths and digests. Offsets are implicit and cannot alias another entry.
 */
#pragma once

#include "CoreMinimal.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformProperties.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"

/// Wire constraints independent of the host loader and both execution backends.
namespace Mod::PackageWire
{
/// Header and manifest advance together. Nested game releases and extension contracts keep their own schemas.
inline constexpr uint8 WireVersion = 7;
/// Fixed little-endian header including the eight-byte magic.
inline constexpr int32 HeaderSize = 56;
/// Maximum archive length in bytes, including both JSON sections.
inline constexpr int64 MaxArchiveSize = 64ll * 1024 * 1024 * 1024;
/// Maximum UTF-8 length of the shared manifest.
inline constexpr int32 MaxManifestSize = 1024 * 1024;
/// Maximum UTF-8 length of the payload index.
inline constexpr int32 MaxIndexSize = 64 * 1024 * 1024;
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
/// Canonical code entry, independent of the optional cook.
inline constexpr TCHAR WasmPath[] = TEXT("Code/Main.wasm");
/// Platform-independent game identity required for every package.
inline constexpr const TCHAR* GameIdentityFields[] = {TEXT("gameProjectId"), TEXT("baseReleaseVersion"),
                                                       TEXT("sdkVersion")};

/// One immutable UE platform and architecture from the shared author and loader catalog.
struct FModCookTarget
{
	/// UBT platform used by the game release.
	const TCHAR* Platform;
	/// Architecture of the game executable.
	const TCHAR* Architecture;
	/// UE cook name, including a texture format where needed.
	const TCHAR* CookPlatform;

	/// @return Canonical platform/architecture key for author requests and diagnostics.
	FString Name() const
	{
		return FString::Printf(TEXT("%s/%s"), Platform, Architecture);
	}
};

/// A package uses at most one entry, identified by platform and architecture.
inline constexpr FModCookTarget SupportedCookTargets[] = {
#include "ModPackageTargets.inl"
};

/// @return The architecture of the current process, or an empty string for unsupported CPUs.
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

/// @return The local Editor default or running game target. Unsupported hosts have no native cook.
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

/// @return The virtual root of the GUID-named plugin inside the author project.
inline FString ModContentRoot(const FString& ProjectName, const FString& PluginName)
{
	return ProjectName + TEXT("/Plugins/") + PluginName + TEXT("/Content/");
}

/// Shared header fields. The payload range is [HeaderSize + ManifestSize, IndexOffset).
struct FArchiveLayout
{
	/// Size of the manifest immediately following the header.
	uint64 ManifestSize = 0;
	/// First byte after the last payload.
	uint64 IndexOffset = 0;
	/// Size of the final JSON index.
	uint64 IndexSize = 0;
};

/// Fixed 64-bit words in file order. Header and section offsets stay identical on all hosts.
enum EHeaderWord : int32
{
	Magic, VersionAndSize, ManifestOffset, ManifestBytes, IndexPosition, IndexBytes, ArchiveBytes, WordCount
};
static_assert(WordCount * 8 == HeaderSize);

/// ASCII UMFMOD followed by two zero bytes, stored little endian.
inline constexpr uint64 ArchiveMagic = 0x0000444f4d464d55ull;
/// Version, zero flags and header length packed into the second word.
inline constexpr uint64 HeaderTag = (uint64(HeaderSize) << 32) | WireVersion;

/** @brief Writes the fixed header into a caller-owned buffer after all payloads have been written.
 * @pre Layout contains the sizes of the bounded manifest and index actually serialized.
 */
inline void EncodeHeader(const FArchiveLayout& Layout, uint8 (&Bytes)[HeaderSize])
{
	const uint64 Words[WordCount] = {ArchiveMagic, HeaderTag, HeaderSize, Layout.ManifestSize, Layout.IndexOffset,
	                                 Layout.IndexSize, Layout.IndexOffset + Layout.IndexSize};
	for (int32 I = 0; I < HeaderSize; ++I)
	{
		Bytes[I] = static_cast<uint8>(Words[I / 8] >> (8 * (I % 8)));
	}
}

/** @brief Checks all fixed fields and section bounds before allocating either JSON section.
 * @return False for an unsupported version or invalid lengths. Discard Out on failure.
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

/// @return Whether a bounded payload has the standard core WASM magic and binary version. ABI checks belong to ModWASM.
inline bool IsWasm(TConstArrayView<uint8> Bytes)
{
	constexpr uint8 Prefix[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
	return Bytes.Num() >= 8 && Bytes.Num() <= MaxWasmSize && FMemory::Memcmp(Bytes.GetData(), Prefix, 8) == 0;
}

/// @return Whether a slash-delimited path is safe to materialize under the package cache on all targets.
inline bool ValidRelativePath(FStringView Path)
{
	if (Path.IsEmpty() || Path.Len() > 512 || Path[0] == '/' || Path.EndsWith(TEXT("/")) ||
	    Path.Contains(TEXT("..")) || Path.Contains(TEXT("\\")) || Path.Contains(TEXT(":")))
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

/// @return True for loose executable payloads and nested packages forbidden inside cooked data.
inline bool IsExecutableOrContainer(const FString& Path)
{
	const FString Type = FPaths::GetExtension(Path).ToLower();
	for (const TCHAR* Forbidden : {TEXT("pak"), TEXT("utoc"), TEXT("ucas"), TEXT("sig"), TEXT("mod"), TEXT("dll"),
	                               TEXT("exe"), TEXT("so"), TEXT("dylib"), TEXT("wasm"), TEXT("cwasm"), TEXT("pyd"),
	                               TEXT("bundle"), TEXT("uplugin"), TEXT("uproject"), TEXT("bat"), TEXT("cmd"),
	                               TEXT("ps1"), TEXT("sh")})
	{
		if (Type == Forbidden)
		{
			return true;
		}
	}
	return FPaths::GetCleanFilename(Path).Contains(TEXT(".so."));
}

/// @return Whether Path is a canonical cooked generated class under this package's own root.
inline bool IsBlueprintEntry(const FString& Path, const FString& Root)
{
	FString Package, Class;
	return Path.Len() <= 512 && Path.StartsWith(Root, ESearchCase::CaseSensitive) &&
	       Path.Split(TEXT("."), &Package, &Class) && Package.Len() > Root.Len() &&
	       ValidRelativePath(Package.Mid(1)) && FPackageName::IsValidTextForLongPackageName(Package) &&
	       Class.Equals(FPackageName::GetShortName(Package) + TEXT("_C"), ESearchCase::CaseSensitive);
}

/// @return Whether a required identifier is a bounded JSON string without control characters or outer whitespace.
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

/// @return Whether the manifest carries exactly the game identity shared by all payloads.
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

/// @return Whether the program declares a well-formed SDK wire protocol. The runtime checks the supported ABI.
inline bool ValidWasmProgram(const FJsonObject& Manifest)
{
	const TSharedPtr<FJsonObject>* Program = nullptr;
	FString Target, Module;
	double Version = 0;
	return Manifest.TryGetObjectField(TEXT("wasmProgram"), Program) && *Program && (*Program)->Values.Num() == 3 &&
	       ReadToken(**Program, TEXT("target"), Target) && Target.Equals(TEXT("wasm32"), ESearchCase::CaseSensitive) &&
	       ReadToken(**Program, TEXT("module"), Module) && (*Program)->HasTypedField<EJson::Number>(TEXT("abiVersion")) &&
	       (*Program)->TryGetNumberField(TEXT("abiVersion"), Version) && Version > 0 && Version <= MAX_uint32 &&
	       Version == static_cast<uint32>(Version);
}

/// @return Whether the extensions can run without any cooked package root.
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

/// @return Whether all automatic callback triples are well formed and distinct within one class.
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
		    !ReadToken(**Object, TEXT("operationId"), Operation) || !ReadToken(**Object, TEXT("signatureId"), Signature) ||
		    !ReadToken(**Object, TEXT("stage"), Stage))
		{
			return false;
		}
		const bool bHook = Operation.StartsWith(TEXT("hook/"), ESearchCase::CaseSensitive);
		const bool bEvent = Operation.StartsWith(TEXT("event/"), ESearchCase::CaseSensitive);
		const bool bHookStage = Stage.Equals(TEXT("Pre"), ESearchCase::CaseSensitive) ||
		                        Stage.Equals(TEXT("On"), ESearchCase::CaseSensitive) ||
		                        Stage.Equals(TEXT("Post"), ESearchCase::CaseSensitive);
		if (bHook ? !bHookStage : bEvent ? !Stage.Equals(TEXT("Event"), ESearchCase::CaseSensitive)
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

/** @brief Validates the common class schema before publishing or consuming any records.
 * @param OutWasm Set on success iff at least one implementation requires the shared WASM entry.
 * @param OutContent Set on success iff the package needs a single cooked container set.
 * @return False on inconsistent payload declarations, duplicate class identities or malformed callbacks.
 */
inline bool ReadPrograms(const FJsonObject& Manifest, bool& OutWasm, bool& OutContent)
{
	const TArray<TSharedPtr<FJsonValue>>* Classes = nullptr;
	FString Root;
	OutContent = Manifest.HasField(TEXT("target"));
	if (!Manifest.TryGetStringField(TEXT("packageRoot"), Root) || Root.IsEmpty() ||
	    (OutContent && !Manifest.HasTypedField<EJson::Object>(TEXT("target"))) ||
	    !Manifest.TryGetArrayField(TEXT("implementations"), Classes) || Classes->Num() > MaxImplementations ||
	    (!Classes->IsEmpty() && !Manifest.HasTypedField<EJson::Object>(TEXT("extensions"))))
	{
		return false;
	}
	OutWasm = false;
	TSet<FString> Ids;
	for (const auto& Value : *Classes)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FString Id, Parent, Scope, Kind, Entry;
		if (!Value || !Value->TryGetObject(Item) || !*Item || (*Item)->Values.Num() != 6 ||
		    !ReadToken(**Item, TEXT("classId"), Id) || !ReadToken(**Item, TEXT("parentTypeId"), Parent) ||
		    Parent.Len() >= NAME_SIZE || !ReadToken(**Item, TEXT("scope"), Scope) || !ReadToken(**Item, TEXT("executorKind"), Kind) ||
		    !ReadToken(**Item, TEXT("entry"), Entry) || !ValidCallbacks(**Item) || Ids.Contains(Id) ||
		    (!Scope.Equals(TEXT("GameInstance"), ESearchCase::CaseSensitive) &&
		     !Scope.Equals(TEXT("World"), ESearchCase::CaseSensitive)))
		{
			return false;
		}
		Ids.Add(Id);
		if (Kind.Equals(TEXT("Wasm"), ESearchCase::CaseSensitive))
		{
			OutWasm = true;
		}
		else if (!Kind.Equals(TEXT("Blueprint"), ESearchCase::CaseSensitive) || !OutContent ||
		         !IsBlueprintEntry(Entry, Root))
		{
			return false;
		}
	}
	return (OutWasm || OutContent) && (OutContent || HasOnlyLogicalExtensions(Manifest)) &&
	       (OutWasm ? ValidWasmProgram(Manifest) : !Manifest.HasField(TEXT("wasmProgram")));
}
} // namespace Mod::PackageWire
