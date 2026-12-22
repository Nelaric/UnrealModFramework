// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageLinker.cpp
 * @brief Resolves the portable object graph to shared Legacy and Zen package
 * tables.
 */
#include "Package/ModPackageLinker.h"

#include "ModPortableContent.h"
#include "ModPortableDependencies.h"

namespace ModContent
{
namespace
{
/** @brief The graph validator has already bounded every signed reference
 * against its table.
 */
FPackageIndex PackageIndex(int32 Index)
{
	if (Index > 0)
	{
		return FPackageIndex::FromExport(Index - 1);
	}
	return Index < 0 ? FPackageIndex::FromImport(-Index - 1) : FPackageIndex();
}

/** @brief Process name ids are keys only. The output order is defined solely
 * by the input tables.
 */
struct FNameTable
{
	TMap<FNameEntryId, int32> Indices;
	TArray<int32> PortableToLocal;
	TArray<FName> Names;

	int32 Add(FName Name)
	{
		int32& Index = Indices.FindOrAdd(Name.GetDisplayIndex(), INDEX_NONE);
		if (Index == INDEX_NONE)
		{
			Index = Names.Emplace(Name, NAME_NO_NUMBER_INTERNAL);
		}
		return Index;
	}

	FName AddObjectName(const FString& Text)
	{
		const FName Name(*Text);
		Add(Name);
		return Name;
	}

	void MapPortableNames(TConstArrayView<FString> Source)
	{
		PortableToLocal.Reserve(Source.Num());
		Indices.Reserve(Source.Num());
		Names.Reserve(Source.Num());
		for (const FString& Text : Source)
		{
			// The number already lives in the fixup. A literal base ending in "_42"
			// must retain its suffix even when a second instance number is supplied.
			PortableToLocal.Add(Add(FName(*Text, NAME_NO_NUMBER_INTERNAL, false)));
		}
	}
};

bool LinkVersions(const FPortablePackage& Source, FLinkedPackage& Linked, FString& Error)
{
	for (const FPortableVersion& Version : Source.CustomVersions)
	{
		const TOptional<FCustomVersion> Installed = FCurrentCustomVersions::Get(Version.Key);
		if (!Installed.IsSet() || Installed->Version != Version.Version)
		{
			Error = FString::Printf(TEXT("Package '%s' requires custom version %s at revision %d."),
			                        *Source.PackageName, *Version.Key.ToString(), Version.Version);
			return false;
		}
		Linked.CustomVersions.SetVersion(Version.Key, Version.Version, NAME_None);
	}
	Linked.CustomVersions.SortByKey();
	return true;
}

void LinkImports(const FPortablePackage& Source, FNameTable& Names, FLinkedPackage& Linked)
{
	Linked.Imports.Reserve(Source.Imports.Num());
	for (const FPortableImport& Symbol : Source.Imports)
	{
		FObjectImport& Import = Linked.Imports.AddDefaulted_GetRef();
		Import.ObjectName = Names.AddObjectName(Symbol.ObjectName);
		Import.ClassName = Names.AddObjectName(Symbol.ClassName);
		Import.ClassPackage = Names.AddObjectName(Symbol.ClassPackage);
		Import.OuterIndex = PackageIndex(Symbol.Outer);
	}
	for (const FString& Reference : Source.SoftReferences)
	{
		Linked.SoftReferences.Emplace(*Reference);
	}
}

void LinkDependencies(const FPortablePackage& Source, int32 Index, FObjectExport& Export, TArray<FPackageIndex>& Edges)
{
	TSet<int32> Groups[4];
	GatherDependencies(Source, Index, Groups);
	Export.FirstExportDependency = Edges.Num();
	Export.SerializationBeforeSerializationDependencies = Groups[0].Num();
	Export.CreateBeforeSerializationDependencies = Groups[1].Num();
	Export.SerializationBeforeCreateDependencies = Groups[2].Num();
	Export.CreateBeforeCreateDependencies = Groups[3].Num();
	for (const TSet<int32>& Group : Groups)
	{
		for (int32 Dependency : Group)
		{
			Edges.Add(PackageIndex(Dependency));
		}
	}
	if (Edges.Num() == Export.FirstExportDependency)
	{
		Export.FirstExportDependency = INDEX_NONE;
	}
}

bool RelocateExport(const FPortableExport& Object, const FNameTable& Names, TArray<uint8>& Payload)
{
	// Resource specialization may have changed the byte lengths and rebased fixups
	// since graph admission. Check their final spans before accessing the output.
	if (Object.Data.Num() > MaxSectionSize - Payload.Num() || Object.ScriptStart < 0 ||
	    Object.ScriptEnd < Object.ScriptStart || Object.ScriptEnd > Object.Data.Num())
	{
		return false;
	}
	const int32 Base = Payload.Num();
	Payload.Append(Object.Data);
	int32 End = 0;
	for (const FRelocation& Fixup : Object.Relocations)
	{
		const bool bName = Fixup.Kind == ERelocation::Name;
		const int32 Width = bName ? 8 : 4;
		if (Fixup.Offset < End || Fixup.Offset > Object.Data.Num() - Width ||
		    (bName && !Names.PortableToLocal.IsValidIndex(Fixup.Index)) ||
		    (!bName && Fixup.Kind != ERelocation::Object))
		{
			return false;
		}
		static_assert(PLATFORM_LITTLE_ENDIAN);
		const int32 Words[] = {bName ? Names.PortableToLocal[Fixup.Index] : Fixup.Index, Fixup.Number};
		FMemory::Memcpy(Payload.GetData() + Base + Fixup.Offset, Words, Width);
		End = Fixup.Offset + Width;
	}
	return true;
}

bool LinkExports(const FPortablePackage& Source, FNameTable& Names, FLinkedPackage& Linked, FString& Error)
{
	bool bContainsAsset = false;
	TSet<TPair<int32, FName>> ExportNames;
	Linked.Exports.Reserve(Source.Exports.Num());
	for (int32 Index = 0; Index < Source.Exports.Num(); ++Index)
	{
		const FPortableExport& Object = Source.Exports[Index];
		FObjectExport& Export = Linked.Exports.AddDefaulted_GetRef();
		Export.ObjectName = Names.AddObjectName(Object.ObjectName);
		bool bCollision = false;
		ExportNames.Emplace(TPair<int32, FName>(Object.Outer, Export.ObjectName), &bCollision);
		if (bCollision || Export.ObjectName.IsNone())
		{
			Error = FString::Printf(TEXT("Native export name '%s' is ambiguous in '%s'."), *Object.ObjectName,
			                        *Source.PackageName);
			return false;
		}
		Export.ClassIndex = PackageIndex(Object.Class);
		Export.OuterIndex = PackageIndex(Object.Outer);
		Export.SuperIndex = PackageIndex(Object.Super);
		Export.TemplateIndex = PackageIndex(Object.Template);
		Export.ObjectFlags = static_cast<EObjectFlags>(Object.ObjectFlags);
		Export.bIsAsset = Object.bIsAsset;
		bContainsAsset |= Object.bIsAsset;
		Export.SerialOffset = Linked.Payload.Num();
		Export.SerialSize = Object.Data.Num();
		Export.ScriptSerializationStartOffset = Object.ScriptStart;
		Export.ScriptSerializationEndOffset = Object.ScriptEnd;
		if (!RelocateExport(Object, Names, Linked.Payload))
		{
			Error = FString::Printf(TEXT("Invalid materialized export stream '%s' in '%s'."), *Object.ObjectName,
			                        *Source.PackageName);
			return false;
		}
		LinkDependencies(Source, Index, Export, Linked.Dependencies);
	}
	if (!bContainsAsset)
	{
		Linked.PackageFlags |= PKG_ContainsNoAsset;
	}
	return true;
}
} // namespace

bool LinkPackage(const FPortablePackage& Source, FLinkedPackage& Out, FString& Error)
{
	FLinkedPackage Linked;
	Linked.PackageName = Source.PackageName;
	Linked.PackageFlags = Source.PackageFlags | PKG_Cooked | PKG_FilterEditorOnly;
	if (!LinkVersions(Source, Linked, Error))
	{
		return false;
	}
	FNameTable Names;
	Names.MapPortableNames(Source.Names);
	LinkImports(Source, Names, Linked);
	if (!LinkExports(Source, Names, Linked, Error))
	{
		return false;
	}
	Linked.Names = MoveTemp(Names.Names);
	Out = MoveTemp(Linked);
	return true;
}
} // namespace ModContent
