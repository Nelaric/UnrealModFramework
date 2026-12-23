// Copyright (c) 2026 Nelaric Contributors
/** @file ModAssetReference.h
 * @brief Asset declarations shared by language adapters and the game host.
 */
#pragma once

#include "CoreMinimal.h"
#include "Misc/PackageName.h"

/// Script asset identities are scoped to a single installed Mod.
namespace Mod
{
/** @brief A saved source object and the exact target selected by migration.
 * A class reference uses the Blueprint asset as its source.
 */
struct FAssetReference
{
	/// Canonical object path under the author project's /Game mount.
	FString Source;
	/// Remapped object or generated class path, empty before migration.
	FString Path;
	/// Reflected name or qualified type path, without a C++ prefix.
	FString Type;
	/// Implementation ID for instance fields, empty for shared declarations.
	FString Owner;
	/// A class reference denotes a subclass of Type.
	bool bClass = false;
	/// Soft declarations collect dependencies without retaining the asset.
	bool bSoft = false;

	/** @brief Normalize object paths copied from the Content Browser.
	 * @param Value Literal asset or generated class path.
	 * @param bClassPath Whether the declaration selects a class.
	 * @return The source asset object path or an empty string on error.
	 */
	static FString SourcePath(const FString& Value, bool bClassPath)
	{
		FString Object = FPackageName::ExportTextPathToObjectPath(Value);
		if (!Object.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || Object.Len() > 512 ||
		    Object.Contains(TEXT(":")) || !FPackageName::IsValidObjectPath(Object))
		{
			return {};
		}
		const FString Package = FPackageName::ObjectPathToPackageName(Object);
		if (bClassPath && Object == Package + TEXT(".") + FPackageName::GetShortName(Package) + TEXT("_C"))
		{
			Object.LeftChopInline(2);
		}
		return Object;
	}

	/** @brief Determine whether this declaration pins an asset on activation.
	 * @param ClassId Empty for session startup or the activated class ID.
	 * @return True when this owner holds a hard reference.
	 */
	bool LoadsWith(const FString& ClassId) const
	{
		return !bSoft && Owner == ClassId;
	}
};

/** @brief A bounded set of script declarations. The same asset may be
 * referenced with different target types or load policies.
 */
struct FAssetReferences
{
	/// Unique declarations in discovery order.
	TArray<FAssetReference> Entries;

	/** @brief Add a literal reference without loading its target.
	 * @param Ref Source, type, kind and lifetime from the language adapter.
	 * @return False for malformed, conflicting or oversized declarations.
	 */
	bool Add(FAssetReference Ref)
	{
		Ref.Source = FAssetReference::SourcePath(Ref.Source, Ref.bClass);
		if (Ref.Source.IsEmpty() || Ref.Type.IsEmpty() || Ref.Type.Len() >= NAME_SIZE || Ref.Owner.Len() > 512 ||
		    Ref.Type.Contains(TEXT(":")))
		{
			return false;
		}
		for (const auto& Existing : Entries)
		{
			if (Existing.Source == Ref.Source && Existing.Type == Ref.Type && Existing.bClass == Ref.bClass &&
			    Existing.Owner == Ref.Owner && Existing.bSoft == Ref.bSoft)
			{
				return Existing.Path == Ref.Path;
			}
		}
		if (Entries.Num() >= 4096)
		{
			return false;
		}
		Entries.Add(MoveTemp(Ref));
		return true;
	}

	/** @brief Include hard and soft declarations in the packaging roots.
	 * @param Roots Source packages shared with Blueprints and extensions.
	 */
	void AppendRoots(TSet<FName>& Roots) const
	{
		for (const FAssetReference& Ref : Entries)
		{
			Roots.Add(FName(*FPackageName::ObjectPathToPackageName(Ref.Source)));
		}
	}

	/** @brief Load only the hard dependencies of one activating owner.
	 * @param Owner Empty for shared declarations or a receiver class ID.
	 * @param Load Consumer that resolves and retains each target.
	 * @return False on the first unresolved hard dependency.
	 */
	bool LoadHard(const FString& Owner, TFunctionRef<bool(const FAssetReference&)> Load) const
	{
		for (const auto& Ref : Entries)
		{
			if (Ref.LoadsWith(Owner) && !Load(Ref))
			{
				return false;
			}
		}
		return true;
	}
};
} // namespace Mod
