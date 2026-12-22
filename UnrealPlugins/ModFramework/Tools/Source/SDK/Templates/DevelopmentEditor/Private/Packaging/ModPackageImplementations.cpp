// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageImplementations.cpp
 * @brief Bind migrated Blueprint classes to published SDK identities.
 */
#include "ModPackageImplementations.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/BlueprintSupport.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#if defined(UMF_WITH_GAME_EXPORT) && UMF_WITH_GAME_EXPORT
#include "../ModServiceNode.h"
#include "GameExportBlueprintSDK.h"
#endif
#include "UObject/UObjectGlobals.h"
#include "Misc/PackageName.h"
#include "ModPackageFormat.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"

namespace Mod::Editor
{
namespace
{
using FJsonEntries = TArray<TSharedPtr<FJsonValue>>;

#if defined(UMF_WITH_GAME_EXPORT) && UMF_WITH_GAME_EXPORT
void AddCallback(FJsonEntries& Out, const FString& Operation, const FString& Signature, const FString& Stage)
{
	auto Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("operationId"), Operation);
	Entry->SetStringField(TEXT("signatureId"), Signature);
	Entry->SetStringField(TEXT("stage"), Stage);
	Out.Add(MakeShared<FJsonValueObject>(Entry));
}
#endif

bool MergeChannel(FJsonEntries& Contracts, const FString& Id, const FString& Signature)
{
	for (const auto& Value : Contracts)
	{
		const auto& Entry = Value->AsObject();
		if (!Entry)
		{
			return false;
		}
		if (Entry->GetStringField(TEXT("id")).Equals(Id, ESearchCase::CaseSensitive))
		{
			return Entry->GetStringField(TEXT("signature")).Equals(Signature, ESearchCase::CaseSensitive);
		}
	}
	auto Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("id"), Id);
	Entry->SetStringField(TEXT("signature"), Signature);
	Contracts.Add(MakeShared<FJsonValueObject>(Entry));
	return Contracts.Num() <= 256;
}
} // namespace

bool FindModBlueprintRoots(IAssetRegistry& Registry, TSet<FName>& Roots)
{
#if defined(UMF_WITH_GAME_EXPORT) && UMF_WITH_GAME_EXPORT
	FARFilter Filter;
	Filter.PackagePaths.Add(TEXT("/Game"));
	Filter.bRecursivePaths = true;
	Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	Filter.bIncludeOnlyOnDiskAssets = true;
	TArray<FAssetData> Assets;
	if (!Registry.GetAssets(Filter, Assets, /*bSkipARFilteredAssets=*/UMF_WITH_PORTABLE_CONTENT == 0))
	{
		return false;
	}
	// Loading an author Blueprint here would also load its original animation dependencies
	// before the portable compiler can prepare their migrated copies.
	for (const FAssetData& Asset : Assets)
	{
		FString Parent;
		uint32 Flags = 0;
		Asset.GetTagValue(FBlueprintTags::ClassFlags, Flags);
		if ((Flags & (CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_Native)) != 0 ||
		    !Asset.GetTagValue(FBlueprintTags::ParentClassPath, Parent))
		{
			continue;
		}
		Parent = FPackageName::ExportTextPathToObjectPath(Parent);
		if (Parent.StartsWith(TEXT("/Script/")) && ::Mod::SDK::IsBlueprintParent(FindObject<UClass>(nullptr, *Parent)))
		{
			Roots.Add(Asset.PackageName);
		}
	}
#endif
	return true;
}

bool CollectModBlueprints(const TMap<FName, FString>& Migrated, FJsonEntries& Implementations,
                          FAuthorServices& Services, FString& OutError)
{
	if (Migrated.IsEmpty())
	{
		return true;
	}
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	FARFilter Filter;
	Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	// Portable builds select saved Blueprints via the migration map.
	Filter.bIncludeOnlyOnDiskAssets = UMF_WITH_PORTABLE_CONTENT != 0;
	Migrated.GetKeys(Filter.PackageNames);
	TArray<FAssetData> Assets;
	if (!Registry.GetAssets(Filter, Assets, /*bSkipARFilteredAssets=*/UMF_WITH_PORTABLE_CONTENT == 0))
	{
		OutError = TEXT("Cannot enumerate migrated Blueprint assets.");
		return false;
	}
	Assets.Sort([](const FAssetData& Left, const FAssetData& Right)
	            { return Left.PackageName.LexicalLess(Right.PackageName); });
	const UClass* Lifecycle = FindObject<UClass>(nullptr, TEXT("/Script/ModEnv.ModInstance"));
	const UClass* Behavior = FindObject<UClass>(nullptr, TEXT("/Script/ModEnv.ModBehavior"));
	for (const FAssetData& Asset : Assets)
	{
		// Inspect compiled author assets only. Never invoke an override or create an implementation here.
#if UMF_WITH_PORTABLE_CONTENT
		// Loading the original Blueprint would pull its unprepared /Game
		// animation dependencies back into the editor. Bind the exact copy
		// whose generated class the portable compiler will capture.
		const FString ObjectPath = Migrated.FindChecked(Asset.PackageName) + TEXT(".") + Asset.AssetName.ToString();
		const UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *ObjectPath, nullptr, LOAD_NoRedirects);
#else
		const UBlueprint* Blueprint = Cast<UBlueprint>(Asset.GetAsset());
#endif
		UClass* Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
		if (!Class || !Class->GetSuperClass() || Blueprint->Status == BS_Error)
		{
			OutError = TEXT("Invalid compiled Blueprint: ") + Asset.PackageName.ToString();
			return false;
		}
		const bool bLifecycle = Lifecycle && Class->IsChildOf(Lifecycle);
		if (!bLifecycle && (!Behavior || !Class->IsChildOf(Behavior)))
		{
			continue;
		}
#if defined(UMF_WITH_GAME_EXPORT) && UMF_WITH_GAME_EXPORT
		FString ParentId;
		if (!::Mod::SDK::IsBlueprintParent(Class->GetSuperClass()))
		{
			OutError = TEXT("Blueprint must directly extend a published SDK class: ") + Class->GetPathName();
			return false;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			continue;
		}
		const FString& Moved = Migrated.FindChecked(Asset.PackageName);
		const FString Path = Moved + TEXT(".") + Class->GetName();
		if (!CollectBlueprintServices(*Blueprint, TEXT("bp:") + Path, bLifecycle, Services, OutError))
		{
			return false;
		}
		FJsonEntries Callbacks;
		FString Scope;
		// Use the generated SDK table for both the exact parent and the effective ExecuteX overrides.
		const bool bDescribed = ::Mod::SDK::DescribeBlueprintClass(
		    Class, ParentId, Scope,
		    [&Callbacks](const TCHAR* Operation, const TCHAR* Signature, const TCHAR* Stage, const TCHAR*)
		    { AddCallback(Callbacks, Operation, Signature, Stage); });
		if (!bDescribed || Scope != (bLifecycle ? TEXT("GameInstance") : TEXT("World")))
		{
			OutError = TEXT("Unresolved SDK callback on ") + Class->GetPathName();
			return false;
		}
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("classId"), TEXT("bp:") + Path);
		Item->SetStringField(TEXT("parentTypeId"), ParentId);
		Item->SetStringField(TEXT("scope"), Scope);
		Item->SetStringField(TEXT("executorId"), TEXT("Blueprint"));
		Item->SetStringField(TEXT("entry"), Path);
		Item->SetArrayField(TEXT("callbacks"), MoveTemp(Callbacks));
		Implementations.Add(MakeShared<FJsonValueObject>(Item));
#else
		OutError = TEXT("SDK behavior Blueprint requires a published game catalog: ") + Class->GetPathName();
		return false;
#endif
	}
	return true;
}

bool MergeModContracts(const FJsonObject& Generated, const FJsonEntries& Implementations,
                       TSharedPtr<FJsonObject>& Extensions)
{
	if (!Extensions && Implementations.IsEmpty() && Generated.Values.IsEmpty())
	{
		return true;
	}
	if (!Extensions)
	{
		Extensions = MakeShared<FJsonObject>();
		Extensions->SetNumberField(TEXT("schemaVersion"), 3);
	}
	const FJsonEntries* Existing = nullptr;
	FJsonEntries Contracts;
	if (Extensions->TryGetArrayField(TEXT("contracts"), Existing))
	{
		Contracts = *Existing;
	}
	for (const auto& Field : Generated.Values)
	{
		if (Field.Key == TEXT("schemaVersion"))
		{
			if (Field.Value->AsNumber() != 0)
			{
				return false;
			}
			continue;
		}
		const FJsonEntries* Entries = nullptr;
		if (!Field.Value->TryGetArray(Entries))
		{
			return false;
		}
		if (Field.Key == TEXT("contracts"))
		{
			for (const auto& Value : *Entries)
			{
				const auto& Entry = Value->AsObject();
				if (!Entry || !MergeChannel(Contracts, Entry->GetStringField(TEXT("id")),
				                            Entry->GetStringField(TEXT("signature"))))
				{
					return false;
				}
			}
			continue;
		}
		FJsonEntries Combined;
		if (Extensions->TryGetArrayField(Field.Key, Existing))
		{
			Combined = *Existing;
		}
		for (const auto& Entry : *Entries)
		{
			if (!Combined.ContainsByPredicate([&Entry](const auto& Other)
			                                  { return FJsonValue::CompareEqual(*Entry, *Other); }))
			{
				Combined.Add(Entry);
			}
		}
		if (Combined.Num() > 256)
		{
			return false;
		}
		Extensions->SetArrayField(Field.Key, MoveTemp(Combined));
	}
	for (const auto& Item : Implementations)
	{
		const auto& Descriptor = Item->AsObject();
		if (!Descriptor || !PackageWire::ValidCallbacks(*Descriptor))
		{
			return false;
		}
		for (const auto& Value : Descriptor->GetArrayField(TEXT("callbacks")))
		{
			const auto& Callback = Value->AsObject();
			const FString Id = Callback->GetStringField(TEXT("operationId"));
			if ((Id.StartsWith(TEXT("hook/")) || Id.StartsWith(TEXT("event/"))) &&
			    !MergeChannel(Contracts, Id, Callback->GetStringField(TEXT("signatureId"))))
			{
				return false;
			}
		}
	}
	Extensions->SetArrayField(TEXT("contracts"), MoveTemp(Contracts));
	return true;
}
} // namespace Mod::Editor
