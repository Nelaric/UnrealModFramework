// Copyright (c) 2026 Nelaric Contributors
/** @file ModSourceBindings.cpp
 * @brief Accounts for every source package and generated streaming cell.
 */
#include "ModSourceBindings.h"

#include "ModPortableContent.h"

#include "Algo/BinarySearch.h"
#include "UObject/ObjectMacros.h"

namespace ModContent
{
namespace
{
// A map's name in the object table is its source world's name. The
// generated package itself has a different short name based on the cell.
bool IsEngineType(const FPortablePackage& Package, const FPortableExport& Object, const TCHAR* Name)
{
	if (Object.Class >= 0 || Object.Class < -Package.Imports.Num())
	{
		return false;
	}
	const FPortableImport& Class = Package.Imports[-Object.Class - 1];
	if (Class.Outer >= 0 || Class.Outer < -Package.Imports.Num())
	{
		return false;
	}
	const FPortableImport& Script = Package.Imports[-Class.Outer - 1];
	return Class.ObjectName.Equals(Name, ESearchCase::CaseSensitive) && !Script.Outer &&
	       Script.ObjectName.Equals(TEXT("/Script/Engine"), ESearchCase::CaseSensitive);
}

bool HasWorld(const FPortablePackage& Package, const FString& Owner)
{
	int32 Slash = INDEX_NONE;
	Owner.FindLastChar(TEXT('/'), Slash);
	const FString ShortName = Owner.Mid(Slash + 1);
	const int32 Index = Package.Exports.IndexOfByPredicate(
	    [&Package, &ShortName](const FPortableExport& Object)
	    {
		    return !Object.Outer && Object.ObjectName.Equals(ShortName, ESearchCase::CaseSensitive) &&
		           IsEngineType(Package, Object, TEXT("World"));
	    });
	return Index != INDEX_NONE &&
	       Package.Exports.ContainsByPredicate(
	           [&Package, Index](const FPortableExport& Object)
	           { return Object.Outer == Index + 1 && IsEngineType(Package, Object, TEXT("Level")); });
}

bool HasSoftReference(const FPortablePackage& Package, const FString& Name)
{
	return Algo::BinarySearch(Package.SoftReferences, Name, [](const FString& A, const FString& B)
	                          { return A.Compare(B, ESearchCase::CaseSensitive) < 0; }) != INDEX_NONE;
}

/// Owns one claim bit per source file and one owner per migrated world.
class FSourceBindings
{
public:
	explicit FSourceBindings(TConstArrayView<FString> InPaths) : Paths(InPaths), Claimed(false, InPaths.Num())
	{
	}

	bool Bind(const FPortablePackage& Package, int32 PrefixLength)
	{
		const FString Relative = Package.PackageName.Mid(PrefixLength);
		const bool IsMap = (Package.PackageFlags & PKG_ContainsMap) != 0;
		const FString File = Relative + (IsMap ? TEXT(".umap") : TEXT(".uasset"));
		// A primary file must never shadow a generated package or bypass
		// its owning world by publishing an actor as a standalone asset.
		if (Relative.StartsWith(TEXT("__ExternalActors__/")))
		{
			return false;
		}
		if (Relative.StartsWith(TEXT("__ExternalObjects__/")))
		{
			FString Owner = Relative.Mid(UE_ARRAY_COUNT(TEXT("__ExternalObjects__/")) - 1);
			for (int32 Part = 0; Part < 3; ++Part)
			{
				int32 Slash = INDEX_NONE;
				if (!Owner.FindLastChar(TEXT('/'), Slash))
				{
					return false;
				}
				Owner.LeftInline(Slash);
			}
			if (IsMap || Locate(Owner + TEXT(".umap")) != INDEX_NONE || Locate(Owner + TEXT(".uasset")) == INDEX_NONE)
			{
				return false;
			}
		}
		const int32 Index = Locate(File);
		if (Index != INDEX_NONE)
		{
			if (Claimed[Index] || Relative.Contains(TEXT("/_Generated_/")) || (IsMap && !HasWorld(Package, Relative)))
			{
				return false;
			}
			if (IsMap)
			{
				Worlds.Add(Index, &Package);
			}
			Claimed[Index] = true;
			return Package.SourcePackages.IsEmpty() || (IsMap && BindExternal(Package.SourcePackages, Relative, false));
		}

		// A generated streaming cell has no primary file. Its parent map sorts before it
		// and must have its own real source. Require at least one external actor for the cell.
		FString World, Cell;
		if (!IsMap || !Relative.Split(TEXT("/_Generated_/"), &World, &Cell, ESearchCase::CaseSensitive) ||
		    World.IsEmpty() || Cell.IsEmpty() || Cell.Contains(TEXT("/")))
		{
			return false;
		}
		const int32 Parent = Locate(World + TEXT(".umap"));
		const FPortablePackage* const* Owner = Worlds.Find(Parent);
		return Owner && HasWorld(Package, World) && HasSoftReference(**Owner, Package.PackageName) &&
		       HasSoftReference(Package, (*Owner)->PackageName) && BindExternal(Package.SourcePackages, World, true);
	}

	bool AccountedFor(int32 Index) const
	{
		const FString& Path = Paths[Index];
		// A path cannot name both a directory and a file. Only prefixes containing
		// an extension can be files in a source inventory.
		int32 Dot = INDEX_NONE;
		if (!Path.FindChar('.', Dot))
		{
			return false;
		}
		for (int32 I = Dot + 1; I < Path.Len(); ++I)
		{
			if (Path[I] == '/' && Algo::BinarySearch(Paths, Path.Left(I)) != INDEX_NONE)
			{
				return false;
			}
		}
		if (Path.EndsWith(TEXT(".uasset")) || Path.EndsWith(TEXT(".umap")))
		{
			return Claimed[Index];
		}
		if (Path.StartsWith(TEXT("VirtualizedPayloads/"), ESearchCase::CaseSensitive))
		{
			return true;
		}
		if (!Path.FindLastChar('.', Dot))
		{
			return false;
		}
		const FString Stem =
		    Path.EndsWith(TEXT(".m.ubulk"), ESearchCase::CaseSensitive) ? Path.LeftChop(8) : Path.Left(Dot);
		return Locate(Stem + TEXT(".uasset")) != INDEX_NONE || Locate(Stem + TEXT(".umap")) != INDEX_NONE;
	}

private:
	int32 Locate(const FString& Path) const
	{
		const int32 Found = Algo::BinarySearch(Paths, Path);
		return Found != INDEX_NONE && Paths[Found].Equals(Path, ESearchCase::CaseSensitive) ? Found : INDEX_NONE;
	}

	bool BindExternal(TConstArrayView<FString> Sources, const FString& World, bool NeedsActor)
	{
		const FString ActorRoot = TEXT("__ExternalActors__/") + World + TEXT("/");
		const FString ObjectRoot = TEXT("__ExternalObjects__/") + World + TEXT("/");
		for (int32 Index = 0; Index < Sources.Num(); ++Index)
		{
			const FString& Path = Sources[Index];
			const bool Actor = Path.StartsWith(ActorRoot, ESearchCase::CaseSensitive);
			if ((!Actor && !Path.StartsWith(ObjectRoot, ESearchCase::CaseSensitive)) ||
			    !Path.EndsWith(TEXT(".uasset"), ESearchCase::CaseSensitive) ||
			    (Index > 0 && Sources[Index - 1].Compare(Path, ESearchCase::CaseSensitive) >= 0))
			{
				return false;
			}
			const int32 File = Locate(Path);
			if (File == INDEX_NONE || Claimed[File])
			{
				return false;
			}
			// Both native naming schemes split the identifier over three components.
			// Checking the depth prevents a parent world from claiming a nested world's files.
			const int32 RootLength = Actor ? ActorRoot.Len() : ObjectRoot.Len();
			// A base-36 GUID is split 2/2/21 or 1/2/22 by the editor.
			const FString Stem = Path.Mid(RootLength, Path.Len() - RootLength - 7);
			int32 First = INDEX_NONE;
			if (Stem.Len() != 27 || !Stem.FindChar(TEXT('/'), First) || (First != 1 && (!Actor || First != 2)) ||
			    Stem[First + 3] != TEXT('/'))
			{
				return false;
			}
			for (int32 I = 0; I < Stem.Len(); ++I)
			{
				const TCHAR C = Stem[I];
				if (I != First && I != First + 3 && !(C >= '0' && C <= '9') && !(C >= 'a' && C <= 'z') &&
				    !(C >= 'A' && C <= 'Z'))
				{
					return false;
				}
			}
			Claimed[File] = true;
			NeedsActor = NeedsActor && !Actor;
		}
		return !NeedsActor;
	}

	TConstArrayView<FString> Paths;
	TBitArray<> Claimed;
	TMap<int32, const FPortablePackage*> Worlds;
};
} // namespace

bool ValidateSourceBindings(TConstArrayView<FString> Paths, const FPortableContent& Content, FString& Error)
{
	FSourceBindings Bindings(Paths);
	const int32 PrefixLength = Content.PluginName.Len() + 2;
	for (const FPortablePackage& Package : Content.Packages)
	{
		if (!Bindings.Bind(Package, PrefixLength))
		{
			Error = TEXT("Missing, conflicting or invalid source bindings for ") + Package.PackageName;
			return false;
		}
	}
	for (int32 Index = 0; Index < Paths.Num(); ++Index)
	{
		if (!Bindings.AccountedFor(Index))
		{
			Error = TEXT("Unclaimed source file or incompatible companion path: ") + Paths[Index];
			return false;
		}
	}
	return true;
}
} // namespace ModContent
