// Copyright (c) 2026 Nelaric Contributors
/** @file ModRegistryWriter.cpp
 * @brief Builds registry entries from class symbols, tags and asset bundles.
 */
#include "ModRegistryWriter.h"

#include "Algo/BinarySearch.h"
#include "AssetRegistry/AssetBundleData.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "Misc/PackageName.h"
#include "ModPortableContent.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/NameBatchSerialization.h"
#include "UObject/PrimaryAssetId.h"

namespace ModContent
{
namespace
{
// The five supported target ABIs all have the native registry serializer. In other
// configurations UE's Save can report success after omitting the entire registry.
static_assert(ALLOW_NAME_BATCH_SAVING, "Mod content requires native name batch serialization.");

constexpr int64 RegistryByteLimit = 64ll * 1024 * 1024;

/// Limits tag storage and typed bundle data gathered before serialization.
struct FRegistryBudget
{
	int64 TagBytes = 0;
	int32 RemainingBundleEntries = 262144;
};

/// Bounds the registry image by the maximum size accepted at mount.
class FRegistryBuffer final : public FMemoryWriter
{
public:
	explicit FRegistryBuffer(TArray<uint8>& Output) : FMemoryWriter(Output, true)
	{
		SetFilterEditorOnly(true);
	}

	void Serialize(void* Source, int64 Count) override
	{
		if (IsError() || Count < 0 || Count > RegistryByteLimit - Tell())
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Source, Count);
	}
};

FTopLevelAssetPath RegistryClassPath(const FPortablePackage& Package, int32 Class)
{
	if (Class > 0)
	{
		const FPortableExport& LocalClass = Package.Exports[Class - 1];
		return FTopLevelAssetPath(FName(*Package.PackageName), FName(*LocalClass.ObjectName));
	}

	// The class import's ClassPackage describes its metaclass. Its immediate
	// outer supplies the package defining the asset's actual class.
	const FPortableImport& ImportedClass = Package.Imports[-Class - 1];
	const FPortableImport& Owner = Package.Imports[-ImportedClass.Outer - 1];
	return FTopLevelAssetPath(FName(*Owner.ObjectName), FName(*ImportedClass.ObjectName));
}

// Check against the admitted dependency closure. UE's global path validator
// cannot find the Mod's mount until the native registry is already complete.
bool AddBundlePath(const FPortablePackage& Source, FStringView Path, FAssetBundleEntry& Bundle,
                   TSet<FTopLevelAssetPath>& Seen)
{
	int32 Separator;
	if (Path.Len() >= NAME_SIZE || !Path.FindChar(TEXT('.'), Separator))
	{
		return false;
	}
	const FStringView Package = Path.Left(Separator);
	const FStringView Asset = Path.RightChop(Separator + 1);
	if (!Package.Equals(Source.PackageName, ESearchCase::CaseSensitive) &&
	    Algo::BinarySearch(Source.SoftReferences, Package, [](FStringView A, FStringView B)
	                       { return A.Compare(B, ESearchCase::CaseSensitive) < 0; }) == INDEX_NONE)
	{
		return false;
	}
	if (Asset.IsEmpty() || !FName::IsValidXName(Asset, INVALID_OBJECTNAME_CHARACTERS))
	{
		return false;
	}
	const FTopLevelAssetPath Reference{FName(Package), FName(Asset)};
	if (Reference.GetAssetName().IsNone() || Seen.Contains(Reference))
	{
		return false;
	}
	Seen.Add(Reference);
	Bundle.AssetPaths.Add(Reference);
	return true;
}

// BundleName followed by zero or more tab-separated top-level asset paths.
// Keep this typed value out of UE's reflected ImportText fallback on a worker.
bool ReadBundle(const FPortablePackage& Source, FStringView Row, TSet<FName>& Names, FAssetBundleData& Out,
                FRegistryBudget& Budget)
{
	int32 Separator;
	bool bHasPath = Row.FindChar(TEXT('\t'), Separator);
	const FStringView Name = bHasPath ? Row.Left(Separator) : Row;
	if (Name.IsEmpty() || Name.Len() >= NAME_SIZE || Name.Contains(TEXT("\r")) || --Budget.RemainingBundleEntries < 0)
	{
		return false;
	}
	const FName Key(Name);
	if (Key.IsNone() || Names.Contains(Key))
	{
		return false;
	}
	Names.Add(Key);
	FAssetBundleEntry& Entry = Out.Bundles.Emplace_GetRef(Key);
	TSet<FTopLevelAssetPath> Seen;
	while (bHasPath)
	{
		Row.RightChopInline(Separator + 1);
		bHasPath = Row.FindChar(TEXT('\t'), Separator);
		if (--Budget.RemainingBundleEntries < 0 ||
		    !AddBundlePath(Source, bHasPath ? Row.Left(Separator) : Row, Entry, Seen))
		{
			return false;
		}
	}
	return true;
}

bool ReadBundles(const FPortablePackage& Source, FStringView Text, FAssetBundleData& Out, FRegistryBudget& Budget)
{
	TSet<FName> Names;
	int32 End;
	while (Text.FindChar(TEXT('\n'), End))
	{
		if (!ReadBundle(Source, Text.Left(End), Names, Out, Budget))
		{
			return false;
		}
		Text.RightChopInline(End + 1);
	}
	return ReadBundle(Source, Text, Names, Out, Budget);
}

bool AddRegistryAsset(const FPortablePackage& Package, const FPortableExport& Export, FAssetRegistryState& State,
                      FRegistryBudget& Budget)
{
	const FTopLevelAssetPath Class = RegistryClassPath(Package, Export.Class);
	FAssetDataTagMap Tags;
	TSharedPtr<FAssetBundleData, ESPMode::ThreadSafe> Bundles;
	for (const FPortableAssetTag& Tag : Export.AssetTags)
	{
		// The native writer interns tag strings in a separate intermediate buffer
		// before the output archive can enforce its byte limit.
		Budget.TagBytes += sizeof(TCHAR) * (Tag.Name.Len() + Tag.Value.Len());
		if (Budget.TagBytes > RegistryByteLimit)
		{
			return false;
		}
		const FName Key(*Tag.Name);
		if (Key == GAssetBundleDataName)
		{
			Bundles = MakeShared<FAssetBundleData, ESPMode::ThreadSafe>();
			if (!ReadBundles(Package, Tag.Value, *Bundles, Budget))
			{
				return false;
			}
		}
		else
		{
			// UE interns both primary ID tags when the asset manager queries the registry.
			if ((Key == FPrimaryAssetId::PrimaryAssetTypeTag || Key == FPrimaryAssetId::PrimaryAssetNameTag) &&
			    Tag.Value.Len() >= NAME_SIZE)
			{
				return false;
			}
			Tags.Add(Key, Tag.Value);
		}
	}

	// Cooked registries key external assets by their storage package. The
	// optional owning level path is an editor-only field and must be filtered.
	auto Asset = MakeUnique<FAssetData>(
	    FName(*Package.PackageName), FName(*FPackageName::GetLongPackagePath(Package.PackageName)),
	    FName(*Export.ObjectName), Class, MoveTemp(Tags), TConstArrayView<int32>(), Package.PackageFlags);
	Asset->TaggedAssetBundles = MoveTemp(Bundles);
	State.AddAssetData(Asset.Release());
	return true;
}
} // namespace

bool WriteAssetRegistry(const FPortableContent& Content, TArray<uint8>& Out, FString& Error)
{
	FAssetRegistryState State;
	FRegistryBudget Budget;
	for (const FPortablePackage& Package : Content.Packages)
	{
		for (const FPortableExport& Export : Package.Exports)
		{
			if (Export.bIsAsset && !AddRegistryAsset(Package, Export, State, Budget))
			{
				Error = TEXT("Invalid asset bundle or registry metadata for ") + Package.PackageName + TEXT(".") +
				        Export.ObjectName;
				return false;
			}
		}
	}
	if (!State.GetNumAssets())
	{
		Error = TEXT("The portable content contains no registry assets.");
		return false;
	}

	// Package dependencies are already part of the native loader's import
	// tables. The mount reader consumes only the searchable asset inventory.
	FAssetRegistrySerializationOptions Options;
	Options.bSerializeAssetRegistry = true;
	TArray<uint8> Bytes;
	FRegistryBuffer Buffer(Bytes);
	if (!State.Save(Buffer, Options) || Buffer.IsError() || Bytes.IsEmpty())
	{
		Error = TEXT("The native asset registry could not be encoded within the mount limit.");
		return false;
	}
	Out = MoveTemp(Bytes);
	return true;
}
} // namespace ModContent
