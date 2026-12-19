// Copyright (c) 2026 Nelaric Contributors
/** @file ModAssetClassPath.h
 * @brief Resolves native class names stored in saved asset catalogs.
 * @details The host exporter and author editor use the same rules when
 * an asset predates a native class move in the installed engine.
 */
#pragma once

#if WITH_EDITOR

#include "Dom/JsonObject.h"
#include "Misc/CoreMisc.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

/// Native type identities used by the host asset catalog.
namespace ModContent::AssetClasses
{
/** @brief Checks for a fully qualified native class path.
 * @param Path Candidate in /Script/Module.Class form.
 * @return True for a single class and module outside Mod namespaces.
 * @validation Bounds each name before constructing any FName.
 */
inline bool IsNativePath(const FString& Path)
{
	constexpr int32 PrefixLength = 8;
	if (Path.Len() >= NAME_SIZE || !Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive) ||
	    Path.StartsWith(TEXT("/Script/Mod_")))
	{
		return false;
	}
	int32 Dot = INDEX_NONE;
	for (int32 Index = PrefixLength; Index < Path.Len(); ++Index)
	{
		const TCHAR Ch = Path[Index];
		if (Ch == TEXT('.') && Dot == INDEX_NONE)
		{
			Dot = Index;
		}
		else if (!FChar::IsAlnum(Ch) && Ch != TEXT('_'))
		{
			return false;
		}
	}
	return Dot > PrefixLength && Dot + 1 < Path.Len();
}

/** @brief Checks a class against host declarations and resident types.
 * @param Path Fully qualified path with its original spelling.
 * @param Name Parsed components of Path.
 * @param Contract Host snapshot containing script and schema catalogs.
 * @pre Run on the game thread with a validated native path.
 * @return True for a published class or a public native runtime class.
 * @details A script object entry alone could identify a CDO or struct.
 * Only already registered types can supplement an older snapshot.
 */
inline bool IsKnownClass(const FString& Path, const FCoreRedirectObjectName& Name, const FJsonObject& Contract)
{
	const TSharedPtr<FJsonObject>* Schemas = nullptr;
	const TSharedPtr<FJsonObject>* Schema = nullptr;
	const auto& Scripts = Contract.GetObjectField(TEXT("scriptObjectCatalog"))->Values;
	const auto Script = Scripts.FindId(Path);
	FString Kind;
	if (Scripts.IsValidId(Script) && Scripts.Get(Script).Key.Equals(Path, ESearchCase::CaseSensitive) &&
	    Contract.TryGetObjectField(TEXT("reflectionSchemas"), Schemas) && *Schemas &&
	    (*Schemas)->TryGetObjectField(Path, Schema) && *Schema && (*Schema)->TryGetStringField(TEXT("kind"), Kind) &&
	    Kind.Equals(TEXT("Class"), ESearchCase::CaseSensitive))
	{
		return true;
	}

	UPackage* Package = FindPackage(nullptr, *Name.PackageName.ToString());
	if (!Package || Package->HasAnyPackageFlags(PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer))
	{
		return false;
	}
	const UClass* Type = FindObjectFast<UClass>(Package, Name.ObjectName);
	return IsValid(Type) && Type->HasAnyFlags(RF_Public) && Type->HasAnyClassFlags(CLASS_Native) &&
	       !Type->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists) && !IsEditorOnlyObject(Type) &&
	       Type->GetPathName().Equals(Path, ESearchCase::CaseSensitive);
}

/** @brief Resolves an asset's saved native class to its runtime name.
 * @param SavedPath Class path from the on-disk asset registry.
 * @param Contract Host snapshot with its script catalog already populated.
 * @pre Called on the game thread during export or SDK compilation.
 * @validation Follows only exact class renames to known runtime types.
 * @return The full canonical name, or an empty string if unresolved.
 * @failure Ambiguous, removed or cyclic names cannot authorize an import.
 */
inline FString ResolveNativeClass(const FString& SavedPath, const FJsonObject& Contract)
{
	FString Path = SavedPath;
	for (int32 Depth = 0; Depth < 16 && IsNativePath(Path); ++Depth)
	{
		const FCoreRedirectObjectName Name(Path);
		if (Name.ObjectName.IsNone() || Name.PackageName.IsNone() || !Name.OuterName.IsNone() ||
		    !Name.ToString().Equals(Path, ESearchCase::CaseSensitive))
		{
			return {};
		}
		// Never let an author-side redirect replace an existing host class.
		if (IsKnownClass(Path, Name, Contract))
		{
			return Path;
		}
		if (Path.StartsWith(TEXT("/Script/GameExport.")) ||
		    FCoreRedirects::IsKnownMissing(ECoreRedirectFlags::Type_Class, Name))
		{
			return {};
		}

		// UE also returns asset and package matches for class queries.
		// Reject short names, wildcard rules and changes of object kind.
		TArray<const FCoreRedirect*> Matches;
		FCoreRedirects::GetMatchingRedirects(ECoreRedirectFlags::Type_Class, Name, Matches,
		                                     ECoreRedirectMatchFlags::DisallowPartialLHSMatch);
		FString Next;
		for (const FCoreRedirect* Match : Matches)
		{
			if (Match->RedirectFlags != ECoreRedirectFlags::Type_Class ||
			    !Match->OldName.ToString().Equals(Path, ESearchCase::CaseSensitive))
			{
				continue;
			}
			const FString Destination = Match->NewName.ToString();
			if (Match->OverrideClassName.IsValid() || Destination.IsEmpty() ||
			    Destination.StartsWith(TEXT("/Script/GameExport.")) ||
			    (!Next.IsEmpty() && !Next.Equals(Destination, ESearchCase::CaseSensitive)))
			{
				return {};
			}
			Next = Destination;
		}
		if (Next.IsEmpty() || Next.Equals(Path, ESearchCase::IgnoreCase))
		{
			return {};
		}
		Path = MoveTemp(Next);
	}
	return {};
}
} // namespace ModContent::AssetClasses

#endif // WITH_EDITOR
