// Copyright (c) 2026 Nelaric Contributors
/** @file ModHostObjectImports.cpp
 * @brief Resolves hard imports against the installed game's object table.
 */
#include "ModHostObjectImports.h"

#include "ModHostExportLookup.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "IO/IoDispatcher.h"
#include "IO/PackageStore.h"
#include "Misc/PackageName.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

namespace Mod::Loader::Private
{
namespace HostObjects
{
// Only top-level assets have independent disk records. Look up names
// already known by UE without extending the name pool for a miss.
FAssetData DiskRecord(const IAssetRegistry* Registry, FName PackageName, const FString& RelativePath)
{
	if (!Registry || PackageName.IsNone() || RelativePath.Contains(TEXT(":")))
	{
		return {};
	}
	const FName Asset(*RelativePath, FNAME_Find);
	if (Asset.IsNone())
	{
		return {};
	}
	const FSoftObjectPath Path(FTopLevelAssetPath(PackageName, Asset));
	return Registry->GetAssetByObjectPath(Path, true, false);
}

bool RegisteredClass(FString Saved, const FString& Expected)
{
	// The archived class is canonical. Only the trusted, older registry
	// spelling can move, for example Engine to CoreUObject for a struct.
	if (Saved.Equals(Expected, ESearchCase::IgnoreCase))
	{
		return true;
	}
	if (!Expected.StartsWith(TEXT("/Script/")))
	{
		return false;
	}
	for (int32 Depth = 0; Depth < 16 && Saved.StartsWith(TEXT("/Script/")); ++Depth)
	{
		const FCoreRedirectObjectName Name(Saved);
		if (!Name.OuterName.IsNone() || Name.ObjectName.IsNone() || Name.PackageName.IsNone() ||
		    FCoreRedirects::IsKnownMissing(ECoreRedirectFlags::Type_Class, Name))
		{
			return false;
		}
		TArray<const FCoreRedirect*> Matches;
		FCoreRedirects::GetMatchingRedirects(ECoreRedirectFlags::Type_Class, Name, Matches,
		                                     ECoreRedirectMatchFlags::DisallowPartialLHSMatch);
		FString Destination;
		for (const FCoreRedirect* Match : Matches)
		{
			if (Match->RedirectFlags != ECoreRedirectFlags::Type_Class ||
			    !Match->OldName.ToString().Equals(Saved, ESearchCase::IgnoreCase))
			{
				continue;
			}
			const FString Next = Match->NewName.ToString();
			if (Match->OverrideClassName.IsValid() || !Match->NewName.OuterName.IsNone() ||
			    !Next.StartsWith(TEXT("/Script/")) || Next.StartsWith(TEXT("/Script/Mod_")) ||
			    (!Destination.IsEmpty() && !Destination.Equals(Next, ESearchCase::IgnoreCase)))
			{
				return false;
			}
			Destination = Next;
		}
		if (Destination.Equals(Expected, ESearchCase::IgnoreCase))
		{
			return true;
		}
		if (Destination.IsEmpty() || Destination.Equals(Saved, ESearchCase::IgnoreCase))
		{
			return false;
		}
		Saved = MoveTemp(Destination);
	}
	return false;
}

bool RedirectedPackage(FName Name, EBackend Backend)
{
	if (Backend != EBackend::IoStore || !FIoDispatcher::IsInitialized())
	{
		return false;
	}
	FPackageStore& Store = FPackageStore::Get();
	FPackageStoreReadScope Scope(Store);
	FName Source;
	FPackageId Destination;
	return Store.GetPackageRedirectInfo(FPackageId::FromName(Name), Source, Destination);
}

bool CheckResident(UPackage* Package, const FString& Relative, const FString& Type, bool& bFound)
{
	bFound = false;
	if (!Package)
	{
		return true;
	}
	if (!IsValid(Package) || Package->HasAnyPackageFlags(PKG_PlayInEditor | PKG_InMemoryOnly | PKG_EditorOnly))
	{
		return false;
	}
	UObject* Outer = Package;
	int32 Begin = 0;
	for (int32 Index = 0; Index <= Relative.Len(); ++Index)
	{
		if (Index < Relative.Len() && Relative[Index] != TEXT(':') && Relative[Index] != TEXT('.'))
		{
			continue;
		}
		const FName Part(*Relative.Mid(Begin, Index - Begin), FNAME_Find);
		UObject* Object = Part.IsNone() ? nullptr : FindObjectFast<UObject>(Outer, Part);
		if (!Object)
		{
			// A partially loaded package need not contain every export yet.
			return true;
		}
		if (!IsValid(Object) || Object->GetOuter() != Outer || Object->GetPackage() != Package ||
		    Object->HasAnyFlags(RF_Transient | RF_BeginDestroyed | RF_FinishDestroyed | RF_NewerVersionExists) ||
		    Object->IsA<UObjectRedirector>())
		{
			return false;
		}
		Outer = Object;
		Begin = Index + 1;
	}
	bFound = Outer->HasAnyFlags(RF_Public) && !Outer->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad);
	return Outer->GetPathName(Package).Equals(Relative, ESearchCase::IgnoreCase) &&
	       Outer->GetClass()->GetPathName().Equals(Type, ESearchCase::IgnoreCase);
}
} // namespace HostObjects

bool PrepareHostObjectImports(FPreparedPackage& Package, FPreparationBudget Budget, FString& Error)
{
	using namespace HostObjects;
	int64 Remaining = 256ll * 1024 * 1024;
	for (auto& Group : Package.HostObjectImports)
	{
		const FString& Path = Group.Key;
		if (Budget.IsExpired() || Path.Len() >= NAME_SIZE || Path.StartsWith(TEXT("/Mod_")) ||
		    Path.StartsWith(TEXT("/Script/")) || FPackageName::IsMemoryPackage(Path) ||
		    FPackageName::IsTempPackage(Path) || !FPackageName::IsValidLongPackageName(Path, true))
		{
			Error = TEXT("Invalid or expired host object lookup for ") + Path;
			return false;
		}
		// Disk-only registry queries use the registry read lock and never
		// inspect live UObjects. Recheck records on the game thread.
		const FName Name(*Path, FNAME_Find);
		const IAssetRegistry* Registry = IAssetRegistry::Get();
		TArray<FHostExportQuery> Missing;
		for (auto& Entry : Group.Value.Objects)
		{
			if (Budget.IsExpired())
			{
				Error = TEXT("Host asset lookup timed out.");
				return false;
			}
			if (!DiskRecord(Registry, Name, Entry.Key).IsValid())
			{
				Missing.Add({Entry.Key, Entry.Value});
			}
		}
		if (!Missing.IsEmpty() && !LookupHostExports(Path, Package.Backend, Missing, Remaining, Budget, Error))
		{
			return false;
		}
	}
	return true;
}

bool ValidateHostObjectImports(const FString& Path, const FHostPackageImports& Imports, EBackend Backend,
                               FLoadResult& Result, FPreparationBudget Budget)
{
	using namespace HostObjects;
	check(IsInGameThread());
	const FName Name(*Path);
	if (RedirectedPackage(Name, Backend))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Redirected installed package: ") + Path);
	}
	const IAssetRegistry* Registry = IAssetRegistry::Get();
	UPackage* Resident = FindObjectFast<UPackage>(nullptr, Name);
	for (const auto& Entry : Imports.Objects)
	{
		if (Budget.IsExpired())
		{
			return Fail(Result, ELoadError::TimedOut, TEXT("The host object lookup timed out."));
		}
		const FString Full = Path + TEXT(".") + Entry.Key;
		const FString& Type = Entry.Value.ClassPath;
		bool bResident = false;
		if (Type.Equals(TEXT("/Script/CoreUObject.ObjectRedirector"), ESearchCase::IgnoreCase) ||
		    !CheckResident(Resident, Entry.Key, Type, bResident))
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Invalid resident host import: ") + Full);
		}
		const FAssetData Disk = DiskRecord(Registry, Name, Entry.Key);
		if (Disk.IsValid())
		{
			if (!Disk.IsTopLevelAsset() || Disk.IsRedirector() || Disk.PackageName != Name ||
			    (Disk.PackageFlags &
			     (PKG_EditorOnly | PKG_UncookedOnly | PKG_PlayInEditor | PKG_NotExternallyReferenceable)) ||
			    !Disk.GetObjectPathString().Equals(Full, ESearchCase::IgnoreCase) ||
			    !RegisteredClass(Disk.AssetClassPath.ToString(), Type))
			{
				return Fail(Result, ELoadError::Incompatible,
				            TEXT("Mismatched installed asset: ") + Full + TEXT(" expected ") + Type + TEXT(" found ") +
				                Disk.AssetClassPath.ToString());
			}
		}
		else if (!Entry.Value.bVerifiedExport && !bResident)
		{
			return Fail(Result, ELoadError::Incompatible,
			            TEXT("Missing installed object: ") + Full + TEXT(" of type ") + Type);
		}
	}
	return true;
}
} // namespace Mod::Loader::Private
