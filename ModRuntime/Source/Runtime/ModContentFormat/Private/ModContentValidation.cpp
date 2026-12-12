// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentValidation.cpp
 * @brief Checks ModContentFormat records before they enter native writers.
 */
#include "ModContentValidation.h"

#include "Algo/BinarySearch.h"
#include "Misc/EngineVersion.h"
#include "Misc/PackageName.h"
#include "ModPortableContent.h"
#include "ModPortableDependencies.h"
#include "ModSlotValidation.h"
#include "Properties/ModPropertyValidator.h"
#include "Program/ModProgramValidator.h"

namespace ModContent
{
namespace GraphValidation
{
constexpr int32 MaxOuterDepth = 128;
constexpr int32 MaxEdges = 4 * 1024 * 1024;

bool Reject(FString& Error, const TCHAR* Reason)
{
	Error = Reason;
	return false;
}

bool CanonicalDigest(const FString& Text)
{
	if (Text.Len() != 64)
	{
		return false;
	}
	for (TCHAR C : Text)
	{
		if (!(C >= '0' && C <= '9') && !(C >= 'a' && C <= 'f'))
		{
			return false;
		}
	}
	return true;
}

bool ValidIdentity(const FPortableContent& Content)
{
	FGuid Id;
	// Some installed distributions report changelist zero. Treat it as
	// an exact value, never a wildcard for a numbered engine build.
	return Content.Changelist == FEngineVersion::Current().GetChangelist() && CanonicalDigest(Content.ContractDigest) &&
	       CanonicalDigest(Content.SourceDigest) && Content.PluginName.Len() == 36 &&
	       FGuid::ParseExact(Content.PluginName.Mid(4), EGuidFormats::Digits, Id) && Id.IsValid() &&
	       Content.PluginName.Equals(TEXT("Mod_") + Id.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive);
}

bool ValidName(FStringView Text)
{
	// Do not intern data from unvalidated packages in the process-wide name pool.
	int32 Position;
	return !Text.IsEmpty() && Text.Len() < NAME_SIZE && !Text.FindChar(0, Position);
}

bool ValidObjectName(FStringView Name)
{
	if (!ValidName(Name) || Name.Equals(TEXT("None"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	for (TCHAR C : Name)
	{
		if (C < 32 || C == 127 || C == '\\' || FCString::Strchr(INVALID_OBJECTNAME_CHARACTERS, C))
		{
			return false;
		}
	}
	return true;
}

bool ValidPackageName(const FString& Name)
{
	return ValidName(Name) && FPackageName::IsValidTextForLongPackageName(Name) &&
	       FStringView(Name).RightChop(1).Contains(TEXT("/")) && IsSafePath(Name.Mid(1)) &&
	       !Name.StartsWith(TEXT("/Temp/")) && !Name.StartsWith(TEXT("/Memory/")) &&
	       !Name.Equals(TEXT("/Script/Transient"), ESearchCase::IgnoreCase);
}

// Sort borrowed views instead of interning untrusted names or hashing adversarial strings.
bool Distinct(TArray<FStringView>& Names, ESearchCase::Type Case = ESearchCase::IgnoreCase)
{
	Names.Sort([Case](FStringView A, FStringView B) { return A.Compare(B, Case) < 0; });
	for (int32 I = 1; I < Names.Num(); ++I)
	{
		if (Names[I - 1].Equals(Names[I], Case))
		{
			return false;
		}
	}
	return true;
}

/// Name scoped to an outer, with the original table position.
struct FSymbol
{
	int32 Outer;
	FStringView Name;
	int32 Index;

	bool operator<(const FSymbol& Other) const
	{
		return Outer == Other.Outer ? Name < Other.Name : Outer < Other.Outer;
	}
};

bool IndexSymbols(TArray<FSymbol>& Symbols)
{
	Symbols.Sort();
	for (int32 I = 1; I < Symbols.Num(); ++I)
	{
		if (!(Symbols[I - 1] < Symbols[I]))
		{
			return false;
		}
	}
	return true;
}

/// Lookup tables are bounded by the aggregate export limit.
struct FPackageSymbols
{
	int32 FirstExport = 0;
	TArray<FSymbol> Objects;
};

/// Cross-package symbol resolution without loading UObjects.
struct FGraphIndex
{
	const TArray<FPortablePackage>& Packages;
	TArray<FPackageSymbols> Tables;
	int32 ExportCount = 0;

	explicit FGraphIndex(const FPortableContent& Content) : Packages(Content.Packages)
	{
	}

	bool Build(const FString& PluginName, FString& Error)
	{
		if (Packages.IsEmpty() || Packages.Num() > Limits::MaxPackages)
		{
			return Reject(Error, TEXT("Invalid portable package count."));
		}
		const FString Root = TEXT("/") + PluginName + TEXT("/");
		TArray<FStringView> Paths;
		for (const FPortablePackage& Package : Packages)
		{
			const FString& Path = Package.PackageName;
			if (!Path.StartsWith(Root, ESearchCase::CaseSensitive) || !ValidPackageName(Path) ||
			    (!Paths.IsEmpty() && Paths.Last().Compare(Path, ESearchCase::CaseSensitive) >= 0))
			{
				return Reject(Error, TEXT("Invalid package path, namespace or canonical order."));
			}
			Paths.Add(FStringView(Path));
			if (Package.Exports.IsEmpty() || Package.Exports.Num() > Limits::MaxExports - ExportCount ||
			    Package.Imports.Num() > Limits::MaxImports)
			{
				return Reject(Error, TEXT("Invalid portable object table size."));
			}

			FPackageSymbols& Table = Tables.AddDefaulted_GetRef();
			Table.FirstExport = ExportCount;
			ExportCount += Package.Exports.Num();
			for (int32 I = 0; I < Package.Exports.Num(); ++I)
			{
				const auto& Object = Package.Exports[I];
				if (!ValidObjectName(Object.ObjectName))
				{
					return Reject(Error, TEXT("Invalid portable export name."));
				}
				Table.Objects.Add(FSymbol{Object.Outer, Object.ObjectName, I + 1});
			}
			if (!IndexSymbols(Table.Objects))
			{
				return Reject(Error, TEXT("Duplicate export under the same outer."));
			}
		}
		return Distinct(Paths) || Reject(Error, TEXT("Case-aliased portable packages."));
	}

	// Reserved Mod roots must close over this archive. External host and script
	// symbols require separate host-contract validation after structural checks.
	bool ResolvePackage(const FString& Name, int32& Local) const
	{
		Local = INDEX_NONE;
		if (!ValidPackageName(Name))
		{
			return false;
		}
		if (Name.StartsWith(TEXT("/Mod_")))
		{
			Local = Algo::BinarySearchBy(Packages, Name, &FPortablePackage::PackageName,
			                             [](const FString& A, const FString& B)
			                             { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
			return Local != INDEX_NONE;
		}
		return true;
	}
};

bool CheckTables(const FGraphIndex& Graph, const FPortablePackage& Package, FString& Error)
{
	constexpr uint32 Required = PKG_Cooked | PKG_FilterEditorOnly;
	constexpr uint32 Allowed = Required | PKG_ContainsMap | PKG_ContainsMapData | PKG_ContainsScript;
	if ((Package.PackageFlags & Required) != Required || (Package.PackageFlags & ~Allowed) != 0 ||
	    Package.Names.Num() > Limits::MaxNames || Package.CustomVersions.Num() > Limits::MaxVersions ||
	    Package.SoftReferences.Num() > Limits::MaxSoftReferences || Package.Resources.Num() > Limits::MaxResources)
	{
		return Reject(Error, TEXT("Unsupported package flags or oversized metadata table."));
	}
	TArray<FStringView> Names;
	for (const FString& Name : Package.Names)
	{
		if (!ValidName(Name))
		{
			return Reject(Error, TEXT("Invalid name table entry."));
		}
		Names.Add(FStringView(Name));
	}
	if (!Distinct(Names, ESearchCase::CaseSensitive))
	{
		return Reject(Error, TEXT("Repeated plain name in the package name table."));
	}
	Names.Reset();
	for (const FString& Name : Package.SoftReferences)
	{
		int32 Local;
		if (!Graph.ResolvePackage(Name, Local) ||
		    (!Names.IsEmpty() && Names.Last().Compare(Name, ESearchCase::CaseSensitive) >= 0))
		{
			return Reject(Error, TEXT("Invalid or unresolved soft package reference."));
		}
		Names.Add(FStringView(Name));
	}
	if (!Distinct(Names))
	{
		return Reject(Error, TEXT("Duplicate soft package reference."));
	}
	FGuid Previous;
	for (const FPortableVersion& Entry : Package.CustomVersions)
	{
		if (!Entry.Key.IsValid() || !(Previous < Entry.Key) || Entry.Version < 0)
		{
			return Reject(Error, TEXT("Invalid custom version or noncanonical custom version table."));
		}
		Previous = Entry.Key;
	}
	return true;
}

/// A resolved import is a package root, a local export, or a host symbol.
struct FResolvedImport
{
	int32 PackageIndex = INDEX_NONE;
	int32 Export = 0;
	int32 Depth = 0;
};

// Cross-package imports must name the same class as the referenced export.
// A forward target belongs to a package whose own validation may not have run yet.
bool MatchesClass(const FPortablePackage& Package, int32 Class, const FPortableImport& Import)
{
	if (Class > 0)
	{
		return Class <= Package.Exports.Num() && Package.PackageName == Import.ClassPackage &&
		       Package.Exports[Class - 1].ObjectName == Import.ClassName;
	}
	if (!Class || Class < -Package.Imports.Num())
	{
		return false;
	}
	const auto& Type = Package.Imports[-Class - 1];
	return Type.Outer < 0 && Type.Outer >= -Package.Imports.Num() && Type.ObjectName == Import.ClassName &&
	       Package.Imports[-Type.Outer - 1].ObjectName == Import.ClassPackage;
}

bool ResolveImports(const FGraphIndex& Graph, const FPortablePackage& Package, TArray<FResolvedImport>& Resolved,
                    FString& Error)
{
	TArray<FSymbol> Symbols;
	for (const FPortableImport& Import : Package.Imports)
	{
		int32 ClassOwner;
		if (!Graph.ResolvePackage(Import.ClassPackage, ClassOwner) || !ValidObjectName(Import.ClassName) ||
		    Import.ClassPackage.Len() + Import.ClassName.Len() + 1 >= NAME_SIZE ||
		    (ClassOwner != INDEX_NONE &&
		     Algo::BinarySearch(Graph.Tables[ClassOwner].Objects, FSymbol{0, Import.ClassName, 0}) == INDEX_NONE))
		{
			return Reject(Error, TEXT("Invalid import class path."));
		}

		FResolvedImport Target;
		if (Import.Outer == 0)
		{
			if (!Import.ClassPackage.Equals(TEXT("/Script/CoreUObject"), ESearchCase::CaseSensitive) ||
			    !Import.ClassName.Equals(TEXT("Package"), ESearchCase::CaseSensitive) ||
			    !Graph.ResolvePackage(Import.ObjectName, Target.PackageIndex) ||
			    Import.ObjectName == Package.PackageName)
			{
				return Reject(Error, TEXT("Invalid, missing or self-referencing package import."));
			}
		}
		else
		{
			// V1 emits the outer before each inner import. Enforcing that order
			// rejects cycles and avoids negating a hostile MIN_int32 index.
			if (Import.Outer > 0 || Import.Outer < -Resolved.Num() || !ValidObjectName(Import.ObjectName))
			{
				return Reject(Error, TEXT("Invalid imported object or outer."));
			}
			Target = Resolved[-Import.Outer - 1];
			if (++Target.Depth > MaxOuterDepth)
			{
				return Reject(Error, TEXT("Import nesting exceeds the portable depth limit."));
			}
			if (Target.PackageIndex != INDEX_NONE)
			{
				const auto& Objects = Graph.Tables[Target.PackageIndex].Objects;
				const int32 Found = Algo::BinarySearch(Objects, FSymbol{Target.Export, Import.ObjectName, 0});
				if (Found == INDEX_NONE)
				{
					return Reject(Error, TEXT("Cross-package import has no matching export."));
				}
				Target.Export = Objects[Found].Index;
				const auto& Owner = Graph.Packages[Target.PackageIndex];
				const auto& Export = Owner.Exports[Target.Export - 1];
				if (!(Export.ObjectFlags & RF_Public) || !MatchesClass(Owner, Export.Class, Import))
				{
					return Reject(Error, TEXT("Cross-package import targets a private object or different class."));
				}
			}
		}
		Symbols.Add(FSymbol{Import.Outer, Import.ObjectName, Resolved.Num()});
		Resolved.Add(Target);
	}
	return IndexSymbols(Symbols) || Reject(Error, TEXT("Duplicate import under the same outer."));
}

// Non-script root imports in the Zen name space denote packages, not
// objects. Their table positions are null and cannot be referenced directly.
bool ObjectReference(const FPortablePackage& Package, int32 Ref, bool bAllowScriptRoot = false)
{
	if (Ref >= 0)
	{
		return Ref != 0 && Ref <= Package.Exports.Num();
	}
	if (Ref < -Package.Imports.Num())
	{
		return false;
	}
	const FPortableImport& Import = Package.Imports[-Ref - 1];
	return Import.Outer != 0 ||
	       (bAllowScriptRoot && Import.ObjectName.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive));
}

// A class is top-level. Native class symbols must themselves have the engine's
// Class metatype. Host-specific generated metatypes are checked by the host.
bool ValidClass(const FPortablePackage& Package, int32 Class)
{
	if (Class > 0)
	{
		const auto& Type = Package.Exports[Class - 1];
		return Type.Outer == 0 && !(Type.ObjectFlags & RF_ClassDefaultObject) &&
		       Type.ObjectName.Len() + Package.PackageName.Len() + 1 < NAME_SIZE;
	}
	const auto& Type = Package.Imports[-Class - 1];
	const auto& Owner = Package.Imports[-Type.Outer - 1];
	return Owner.Outer == 0 && Type.ObjectName.Len() + Owner.ObjectName.Len() + 1 < NAME_SIZE &&
	       (!Owner.ObjectName.StartsWith(TEXT("/Script/")) ||
	        (Type.ClassPackage == TEXT("/Script/CoreUObject") && Type.ClassName == TEXT("Class")));
}

bool ValidExport(const FPortablePackage& Package, int32 Index)
{
	const FPortableExport& Object = Package.Exports[Index];
	if ((Object.ObjectFlags & ~static_cast<uint32>(RF_Load)) || !ObjectReference(Package, Object.Class) ||
	    !ValidClass(Package, Object.Class) || Object.Class == Object.Template ||
	    !ObjectReference(Package, Object.Template) || (Object.Super && !ObjectReference(Package, Object.Super)) ||
	    Object.Class == Index + 1 || Object.Template == Index + 1 || Object.Super == Index + 1 ||
	    Object.Data.IsEmpty() || Object.ScriptStart < 0 || Object.ScriptEnd < Object.ScriptStart ||
	    Object.ScriptEnd > Object.Data.Num() || Object.Relocations.Num() > Limits::MaxRelocations)
	{
		return false;
	}
	return !Object.Outer || ObjectReference(Package, Object.Outer);
}

bool ValidAsset(const FPortablePackage& Package, const FPortableExport& Object)
{
	if (!Object.bIsAsset)
	{
		return Object.AssetTags.IsEmpty();
	}
	if (!(Object.ObjectFlags & RF_Public) || (Object.ObjectFlags & RF_ClassDefaultObject) ||
	    Object.AssetTags.Num() > Limits::MaxAssetTags ||
	    Object.ObjectName.Len() + 1 + Package.PackageName.Len() >= NAME_SIZE)
	{
		return false;
	}
	if (Object.Outer > 0)
	{
		return false;
	}

	TArray<FStringView> Names;
	for (const FPortableAssetTag& Tag : Object.AssetTags)
	{
		int32 NullIndex;
		if (Tag.Value.IsEmpty() || !ValidName(Tag.Name) || Tag.Name.Equals(TEXT("None"), ESearchCase::IgnoreCase) ||
		    (!Names.IsEmpty() && Names.Last().Compare(Tag.Name, ESearchCase::CaseSensitive) >= 0) ||
		    Tag.Value.Len() > Limits::MaxTagValueBytes || FStringView(Tag.Value).FindChar(0, NullIndex))
		{
			return false;
		}
		Names.Add(FStringView(Tag.Name));
	}
	return Distinct(Names);
}

int32 RelocationSize(const FPortablePackage& Package, const FRelocation& Fixup, TBitArray<>& UsedResources)
{
	const int32 Index = Fixup.Index;
	switch (Fixup.Kind)
	{
	case ERelocation::Name:
		return Package.Names.IsValidIndex(Index) && Fixup.Number >= 0 ? 8 : 0;
	case ERelocation::Object:
		return ObjectReference(Package, Index, true) && Fixup.Number == 0 ? 4 : 0;
	case ERelocation::Resource:
		if (Package.Resources.IsValidIndex(Index) && Fixup.Number == 0)
		{
			UsedResources[Index] = true;
			return 1;
		}
		break;
	}
	return 0;
}

bool ValidRelocations(const FPortablePackage& Package, const FPortableExport& Object, TBitArray<>& UsedResources)
{
	int32 Next = 0;
	for (const FRelocation& Fixup : Object.Relocations)
	{
		const int32 Width = RelocationSize(Package, Fixup, UsedResources);
		if (!Width || Fixup.Offset < Next || Fixup.Offset > Object.Data.Num() - Width)
		{
			return false;
		}
		Next = Fixup.Offset + Width;
		// A tag boundary cannot split a symbol. Permit a symbol starting or
		// ending at either boundary, which is common for tagged properties.
		if ((Fixup.Offset < Object.ScriptStart && Next > Object.ScriptStart) ||
		    (Fixup.Offset < Object.ScriptEnd && Next > Object.ScriptEnd) ||
		    !FMemory::MemIsZero(Object.Data.GetData() + Fixup.Offset, Width))
		{
			return false;
		}
	}
	return true;
}

// Edges point from each operation to its prerequisites. Eliminate in
// reverse order to avoid recursion on untrusted chains of arbitrary length.
template <typename FGetEdges> bool Acyclic(int32 Count, FGetEdges GetEdges)
{
	TArray<int32> Users;
	Users.SetNumZeroed(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		for (int32 Required : GetEdges(I))
		{
			++Users[Required];
		}
	}
	TArray<int32> Ready;
	for (int32 I = 0; I < Count; ++I)
	{
		if (Users[I] == 0)
		{
			Ready.Add(I);
		}
	}
	int32 Remaining = Count;
	while (!Ready.IsEmpty())
	{
		--Remaining;
		const int32 Current = Ready.Pop(EAllowShrinking::No);
		for (int32 Required : GetEdges(Current))
		{
			if (--Users[Required] == 0)
			{
				Ready.Add(Required);
			}
		}
	}
	return Remaining == 0;
}

bool ValidateResources(const FPortablePackage& Package, TBitArray<>& Used, FString& Error)
{
	const auto& Slots = Package.Resources;
	int32 EdgesLeft = MaxEdges;
	for (int32 I = 0; I < Slots.Num(); ++I)
	{
		const FResourceSlot& Slot = Slots[I];
		if (!ValidObjectName(Slot.Kind) || Slot.Kind.Len() > 128 || Slot.Version == 0 || Slot.Input.IsEmpty() ||
		    Slot.Dependencies.Num() > Limits::MaxDependencies || Slot.Dependencies.Num() > EdgesLeft)
		{
			return Reject(Error, TEXT("Invalid slot descriptor or resource dependency budget exceeded."));
		}
		EdgesLeft -= Slot.Dependencies.Num();
		TSet<int32> Seen;
		for (int32 Dep : Slot.Dependencies)
		{
			if (!Slots.IsValidIndex(Dep) || Dep == I || Seen.Contains(Dep))
			{
				return Reject(Error, TEXT("Invalid or repeated resource dependency."));
			}
			Seen.Add(Dep);
			Used[Dep] = true;
		}
	}
	// In an acyclic graph, marking all incoming edges suffices. Every root
	// must then have been marked by a relocation in an object stream.
	if (Used.Find(false) != INDEX_NONE)
	{
		return Reject(Error, TEXT("Unreferenced portable resource."));
	}
	return Acyclic(Slots.Num(), [&Slots](int32 Index) -> const auto& { return Slots[Index].Dependencies; }) ||
	       Reject(Error, TEXT("Cyclic resource dependencies."));
}

bool ValidDependencies(const FPortablePackage& Package, int32 ObjectIndex)
{
	for (const TArray<int32>& Dependencies : Package.Exports[ObjectIndex].Dependencies)
	{
		if (Dependencies.Num() > Limits::MaxDependencies)
		{
			return false;
		}
		TSet<int32> Seen;
		for (int32 Ref : Dependencies)
		{
			if (!ObjectReference(Package, Ref, true) || Ref == ObjectIndex + 1 || Seen.Contains(Ref))
			{
				return false;
			}
			Seen.Add(Ref);
		}
	}
	return true;
}

/// Even vertices create objects. Odd vertices serialize them.
struct FLoadGraph
{
	const FGraphIndex& Index;
	TArray<TArray<int32>> Edges;
	TArray<FSymbol> Owners;
	int32 EdgesLeft = MaxEdges;

	explicit FLoadGraph(const FGraphIndex& InIndex) : Index(InIndex)
	{
		Edges.SetNum(Index.ExportCount * 2);
		Owners.Reserve(Index.ExportCount);
	}

	// Imported outers may extend only this Mod's own world and external
	// object packages. An export nested inside a host object could otherwise
	// take over the host namespace even when its physical path is safe.
	bool AddOwner(int32 PackageId, const FPortableExport& Object, const TArray<FResolvedImport>& Imports)
	{
		const int32 Base = Index.Tables[PackageId].FirstExport;
		int32 Parent = Object.Outer == 0 ? -PackageId - 1 : Base + Object.Outer - 1;
		if (Object.Outer < 0)
		{
			const FString& Path = Index.Packages[PackageId].PackageName;
			const auto& Import = Imports[-Object.Outer - 1];
			if (!Import.Export ||
			    (!Path.Contains(TEXT("/__ExternalActors__/")) && !Path.Contains(TEXT("/__ExternalObjects__/"))))
			{
				return false;
			}
			Parent = Index.Tables[Import.PackageIndex].FirstExport + Import.Export - 1;
		}
		Owners.Add(FSymbol{Parent, Object.ObjectName, Owners.Num()});
		return true;
	}

	bool CheckOwnership(FString& Error)
	{
		for (const FSymbol& Object : Owners)
		{
			int32 Depth = 0;
			for (int32 Parent = Object.Outer; Parent >= 0; Parent = Owners[Parent].Outer)
			{
				if (++Depth > MaxOuterDepth || Parent == Object.Index)
				{
					return Reject(Error, TEXT("Invalid or excessively deep export ownership chain."));
				}
			}
		}
		// Resolve owner identity across all packages before checking collisions.
		// An external object might otherwise shadow an object stored in its parent package.
		return IndexSymbols(Owners) || Reject(Error, TEXT("External object shadows an existing export."));
	}

	bool AddObject(int32 PackageId, int32 ObjectIndex, const TArray<FResolvedImport>& Imports)
	{
		const int32 Base = Index.Tables[PackageId].FirstExport;
		const int32 Create = 2 * (Base + ObjectIndex);
		Edges[Create + 1].Add(Create);
		TSet<int32> Groups[4];
		GatherDependencies(Index.Packages[PackageId], ObjectIndex, Groups);
		for (int32 Group = 0; Group < 4; ++Group)
		{
			if (Groups[Group].Num() > EdgesLeft)
			{
				return false;
			}
			EdgesLeft -= Groups[Group].Num();
			const int32 Operation = Create + (Group < 2 ? 1 : 0);
			for (int32 Ref : Groups[Group])
			{
				int32 Target = 0;
				if (Ref < 0)
				{
					const FResolvedImport& Import = Imports[-Ref - 1];
					if (Import.PackageIndex == INDEX_NONE)
					{
						continue;
					}
					Target = Index.Tables[Import.PackageIndex].FirstExport + Import.Export - 1;
				}
				else
				{
					Target = Base + Ref - 1;
				}
				const int32 Prerequisite = 2 * Target + (Group % 2 == 0 ? 1 : 0);
				Edges[Operation].Add(Prerequisite);
			}
		}
		return true;
	}

	bool AddPackage(int32 PackageId, FString& Error)
	{
		const FPortablePackage& Package = Index.Packages[PackageId];
		TArray<FResolvedImport> Imports;
		if (!CheckTables(Index, Package, Error) || !ResolveImports(Index, Package, Imports, Error))
		{
			return false;
		}
		TBitArray<> Used(false, Package.Resources.Num());
		TArray<FStringView> Assets;
		for (int32 I = 0; I < Package.Exports.Num(); ++I)
		{
			const FPortableExport& Object = Package.Exports[I];
			if (!ValidExport(Package, I) || !AddOwner(PackageId, Object, Imports) || !ValidAsset(Package, Object))
			{
				Error = Object.ObjectName + TEXT(" has an invalid export descriptor, outer chain or asset metadata.");
				return false;
			}
			if (Object.bIsAsset)
			{
				Assets.Add(FStringView(Object.ObjectName));
			}
			if (!ValidRelocations(Package, Object, Used))
			{
				Error = Object.ObjectName + TEXT(" has an invalid relocation, placeholder or script boundary.");
				return false;
			}
			if (!ValidDependencies(Package, I) || !AddObject(PackageId, I, Imports))
			{
				Error = Object.ObjectName + TEXT(" has invalid or excessive native load dependencies.");
				return false;
			}
		}
		return (Distinct(Assets) || Reject(Error, TEXT("Repeated asset registry name in one package."))) &&
		       ValidateResources(Package, Used, Error);
	}
};
} // namespace GraphValidation

bool ValidateGraph(const FPortableContent& Content, FString& Error)
{
	using namespace GraphValidation;
	if (!ValidIdentity(Content))
	{
		return Reject(Error, TEXT("Invalid portable plugin, content digest or engine identity."));
	}
	FGraphIndex Index(Content);
	if (!Index.Build(Content.PluginName, Error))
	{
		return false;
	}
	FLoadGraph Graph(Index);
	for (int32 I = 0; I < Content.Packages.Num(); ++I)
	{
		if (!Graph.AddPackage(I, Error))
		{
			Error = Content.Packages[I].PackageName + TEXT(": ") + Error;
			return false;
		}
	}
	if (!Graph.CheckOwnership(Error))
	{
		return false;
	}
	if (!Acyclic(Graph.Edges.Num(), [&Graph](int32 I) -> const auto& { return Graph.Edges[I]; }))
	{
		return Reject(Error, TEXT("Native object creation and serialization dependencies form a cycle."));
	}
	// First establish the native owners, then their tagged regions and
	// finally the instruction streams that depend on those boundaries.
	return ValidateSlots(Content, Error) && ValidateProperties(Content, Error) && ValidatePrograms(Content, Error);
}
} // namespace ModContent
