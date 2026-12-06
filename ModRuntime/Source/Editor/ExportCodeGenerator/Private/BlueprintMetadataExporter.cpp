// Copyright (c) 2026 Nelaric Contributors
#include "BlueprintMetadataExporter.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "BlueprintDiscovery.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ModAPIBlueprint.h"
#include "ModBlueprintExportReader.h"
#include "ModExportMetadataOptions.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace
{
using Mod::API::EBlueprintParameter;
using Mod::API::FBlueprintCall;
using Mod::BlueprintIntegration::FExportedAPI;
using Mod::BlueprintIntegration::FExportedExtension;
using Mod::ExportMetadata::EOptionKind;
using Mod::ExportMetadata::FOptions;

bool RecordInputs(FName Package, IAssetRegistry& Registry, TSet<FName>& Seen, TSet<FString>& Files)
{
	TArray<FName> Pending{Package};
	while (!Pending.IsEmpty())
	{
		const FName Name = Pending.Pop(EAllowShrinking::No);
		if (Seen.Contains(Name))
		{
			continue;
		}
		Seen.Add(Name);
		FString Filename;
		if (FPackageName::DoesPackageExist(Name.ToString(), &Filename))
		{
			Filename = FPaths::ConvertRelativePathToFull(Filename);
			Files.Add(Filename);
			Registry.ScanFilesSynchronous({Filename}, true);
			if (const UPackage* Loaded = FindPackage(nullptr, *Name.ToString()))
			{
				const auto Saved = Registry.GetAssetPackageDataCopy(Name);
				if (Loaded->IsDirty() || (Saved && Loaded->GetSavedHash() != Saved->GetPackageSavedHash()))
				{
					UE_LOG(LogTemp, Error, TEXT("%s: Save or reload the Blueprint package dependency."),
					       *Name.ToString());
					return false;
				}
			}
			TArray<FName> Dependencies;
			Registry.GetDependencies(Name, Dependencies, UE::AssetRegistry::EDependencyCategory::Package,
			                         UE::AssetRegistry::EDependencyQuery::Hard);
			Pending.Append(Dependencies);
		}
		else if (!Name.ToString().StartsWith(TEXT("/Script/")))
		{
			UE_LOG(LogTemp, Error, TEXT("%s: Missing Blueprint package dependency."), *Name.ToString());
			return false;
		}
	}
	return true;
}

bool WriteAPI(const FExportedAPI& API, UBlueprint& Blueprint, TSet<FGuid>& Ids, TArray<TSharedPtr<FJsonValue>>& Output)
{
	UFunction* Function = Blueprint.GeneratedClass->FindFunctionByName(API.Function, EIncludeSuperFlag::ExcludeSuper);
	if (!Function || !API.Guid.IsValid() || Ids.Contains(API.Guid) || API.Scope != TEXT("World") ||
	    API.Thread != TEXT("GameThread") || API.FailureRule != TEXT("ReturnError") ||
	    !FOptions::Contains(EOptionKind::APIScope, API.Scope) ||
	    !FOptions::Contains(EOptionKind::APIThread, API.Thread) ||
	    !FOptions::Contains(EOptionKind::APIFailureRule, API.FailureRule))
	{
		UE_LOG(LogTemp, Error, TEXT("%s: Invalid Blueprint API declaration or policy for %s."),
		       *Blueprint.GetPathName(), *API.Function.ToString());
		return false;
	}
	const auto Shape = FBlueprintCall::Describe(*Function);
	if (!Shape.IsSuccess())
	{
		UE_LOG(
		    LogTemp, Error,
		    TEXT(
		        "%s: %s must be a synchronous instance function with scalar parameters and at most one scalar result."),
		    *Blueprint.GetPathName(), *API.Function.ToString());
		return false;
	}
	TArray<TSharedPtr<FJsonValue>> Permissions;
	TSet<FName> UniquePermissions;
	for (const FString& Permission : API.Permissions)
	{
		const FName Name(*Permission);
		if (!FOptions::Contains(EOptionKind::APIPermission, Permission) || UniquePermissions.Contains(Name))
		{
			UE_LOG(LogTemp, Error, TEXT("%s: Invalid or repeated Blueprint API permission '%s'."),
			       *Blueprint.GetPathName(), *Permission);
			return false;
		}
		UniquePermissions.Add(Name);
		Permissions.Add(MakeShared<FJsonValueString>(Permission));
	}
	TArray<TSharedPtr<FJsonValue>> Parameters;
	for (const auto& Parameter : Shape.GetValue())
	{
		auto Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("name"), Parameter.Name.ToString());
		Json->SetStringField(TEXT("propertyClass"), Parameter.PropertyClass.ToString());
		Json->SetStringField(TEXT("role"), Parameter.Role == EBlueprintParameter::Input    ? TEXT("Input")
		                                   : Parameter.Role == EBlueprintParameter::Output ? TEXT("Output")
		                                                                                   : TEXT("Return"));
		Parameters.Add(MakeShared<FJsonValueObject>(Json));
	}
	auto Json = MakeShared<FJsonObject>();
	const FString FunctionName = API.Function.ToString();
	Json->SetStringField(TEXT("guid"), API.Guid.ToString(EGuidFormats::Digits));
	Json->SetStringField(TEXT("function"), FunctionName);
	Json->SetStringField(TEXT("name"), API.PublicName.IsEmpty() ? FunctionName.RightChop(7) : API.PublicName);
	Json->SetStringField(TEXT("version"), API.Version.IsEmpty() ? TEXT("1.0.0") : API.Version);
	Json->SetArrayField(TEXT("permissions"), MoveTemp(Permissions));
	Json->SetArrayField(TEXT("parameters"), MoveTemp(Parameters));
	Ids.Add(API.Guid);
	Output.Add(MakeShared<FJsonValueObject>(Json));
	return true;
}

bool WriteExtension(const FExportedExtension& Entry, UBlueprint& Blueprint, TSet<FGuid>& Ids,
                    TArray<TSharedPtr<FJsonValue>>& Output)
{
	const auto Fail = [&](const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("%s: %s: %s"), *Blueprint.GetPathName(), *Entry.Name.ToString(), Reason);
		return false;
	};
	if (!Entry.bHasPoint)
	{
		UE_LOG(LogTemp, Display, TEXT("%s: %s is declared; connect its extension node to export it."),
		       *Blueprint.GetPathName(), *Entry.Name.ToString());
		return true;
	}
	if (!Entry.Guid.IsValid() || Ids.Contains(Entry.Guid) || !Entry.bSupportedPayload || Entry.ScalarProperty.IsNone())
	{
		return Fail(TEXT("Expected a unique supported declaration for the connected extension node."));
	}
	auto Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("guid"), Entry.Guid.ToString(EGuidFormats::Digits).ToLower());
	Json->SetStringField(TEXT("name"), Entry.Name.ToString());
	Json->SetStringField(TEXT("version"), Entry.Version);
	Json->SetStringField(TEXT("permission"), Entry.Permission.IsNone() ? FString() : Entry.Permission.ToString());
	Json->SetBoolField(TEXT("hook"), Entry.bHook);
	Json->SetStringField(TEXT("scalarProperty"), Entry.ScalarProperty.ToString());
	Json->SetBoolField(TEXT("authorityOnly"), Entry.bAuthorityOnly);
	if (!Entry.StructPath.IsEmpty())
	{
		Json->SetStringField(TEXT("structPath"), Entry.StructPath);
		Json->SetStringField(TEXT("structShape"), Entry.StructLayout);
	}
	if (!Entry.ObjectPath.IsEmpty())
	{
		Json->SetStringField(TEXT("objectPath"), Entry.ObjectPath);
		Json->SetStringField(TEXT("objectViewId"), Entry.ObjectViewId.ToString().ToLower());
	}
	if (Entry.bHook)
	{
		UFunction* Function = Blueprint.GeneratedClass->FindFunctionByName(Entry.Name, EIncludeSuperFlag::ExcludeSuper);
		if (!Function || Entry.Stages.IsEmpty())
		{
			return Fail(TEXT("Expected a compiled original graph and at least one stage."));
		}
		const auto Shape =
		    FBlueprintCall::Describe(*Function, !Entry.StructPath.IsEmpty() || !Entry.ObjectPath.IsEmpty());
		if (!Shape.IsSuccess() || Shape.GetValue().Num() != 2)
		{
			return Fail(TEXT("Hook original graph must take and return the declared payload."));
		}
		const auto& Parameters = Shape.GetValue();
		const FName TypePath(*(Entry.ObjectPath.IsEmpty() ? Entry.StructPath : Entry.ObjectPath));
		if (Parameters[0].PropertyClass != Entry.ScalarProperty || Parameters[0].Role != EBlueprintParameter::Input ||
		    Parameters[1].PropertyClass != Entry.ScalarProperty || Parameters[1].Role == EBlueprintParameter::Input ||
		    Parameters[0].TypePath != TypePath || Parameters[1].TypePath != TypePath)
		{
			return Fail(TEXT("Hook original graph must take and return the declared payload."));
		}
		Json->SetStringField(TEXT("input"), Parameters[0].Name.ToString());
		Json->SetStringField(TEXT("output"), Parameters[1].Name.ToString());
		Json->SetStringField(TEXT("outputRole"),
		                     Parameters[1].Role == EBlueprintParameter::Return ? TEXT("Return") : TEXT("Output"));
		Json->SetBoolField(TEXT("pre"), Entry.Stages.Contains(TEXT("Pre")));
		Json->SetBoolField(TEXT("post"), Entry.Stages.Contains(TEXT("Post")));
		Json->SetBoolField(TEXT("on"), Entry.Stages.Contains(TEXT("On")));
		const int32 Operations = (Entry.Operations.Contains(TEXT("ModifyInputs")) ? 1 : 0) |
		                         (Entry.Operations.Contains(TEXT("Cancel")) ? 2 : 0) |
		                         (Entry.Operations.Contains(TEXT("ModifyResult")) ? 4 : 0) |
		                         (Entry.Operations.Contains(TEXT("Wrap")) ? 8 : 0) |
		                         (Entry.Operations.Contains(TEXT("Replace")) ? 16 : 0);
		Json->SetNumberField(TEXT("operations"), Operations);
	}
	else if (Entry.Scope != TEXT("World") ||
	         (Entry.PublishRule != TEXT("Immediate") && Entry.PublishRule != TEXT("NextTick")))
	{
		return Fail(TEXT("Event must select World scope and a supported publication rule."));
	}
	if (!Entry.bHook && Entry.PublishRule == TEXT("NextTick"))
	{
		Json->SetBoolField(TEXT("queued"), true);
	}
	if (!Entry.bHook && Entry.bImmediateUnsubscribe)
	{
		Json->SetBoolField(TEXT("immediateUnsubscribe"), true);
	}
	Ids.Add(Entry.Guid);
	Output.Add(MakeShared<FJsonValueObject>(Json));
	return true;
}

bool WriteType(const FAssetData& Data, IAssetRegistry& Registry, TSet<FGuid>& Ids, TSet<FName>& Seen,
               TSet<FString>& Files, TArray<TSharedPtr<FJsonValue>>& Output, const TSet<FName>* ExportModules,
               const TSet<FName>* SelectedPlugins)
{
	const FString Asset = Data.GetObjectPathString();
	auto* Blueprint = Cast<UBlueprint>(Data.GetAsset());
	Mod::BlueprintIntegration::FExportIdentity Identity;
	if (!Blueprint)
	{
		UE_LOG(LogTemp, Error, TEXT("%s: Could not load the candidate Blueprint."), *Asset);
		return false;
	}
	if (!Mod::BlueprintIntegration::ReadExportIdentity(*Blueprint, Identity))
	{
		return true;
	}
	const FName Owner = Mod::ExportCodeGenerator::ResolveExportOwner(*Blueprint, Identity.Module, SelectedPlugins);
	if (Owner.IsNone())
	{
		UE_LOG(LogTemp, Error, TEXT("%s: Select a runtime module in the Blueprint export declarations."), *Asset);
		return false;
	}
	if (ExportModules && !ExportModules->Contains(Owner))
	{
		return true;
	}
	if (Identity.TypeId.IsEmpty())
	{
		const FGuid Guid = Blueprint->GetOutermost()->GetPersistentGuid();
		if (!Guid.IsValid())
		{
			UE_LOG(LogTemp, Error, TEXT("%s: Save the Blueprint to establish its persistent identity."), *Asset);
			return false;
		}
		Identity.TypeId = TEXT("bp.") + Guid.ToString(EGuidFormats::Digits).ToLower();
	}
	FString Filename;
	if (Blueprint->GetPathName() != Asset || Blueprint->GetOutermost()->IsDirty() || !Blueprint->ParentClass ||
	    Blueprint->ParentClass->HasAnyClassFlags(CLASS_NewerVersionExists) ||
	    Blueprint->BlueprintType == BPTYPE_LevelScript || Blueprint->BlueprintType == BPTYPE_FunctionLibrary ||
	    !FPackageName::DoesPackageExist(Blueprint->GetOutermost()->GetName(), &Filename))
	{
		UE_LOG(LogTemp, Error, TEXT("%s: Expected a saved, loadable host Blueprint asset."), *Asset);
		return false;
	}
	if (!RecordInputs(Data.PackageName, Registry, Seen, Files))
	{
		return false;
	}
	FCompilerResultsLog Results;
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave, &Results);
	if (Results.NumErrors || !Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass) ||
	    Blueprint->Status == BS_Error || Blueprint->GeneratedClass->HasAnyClassFlags(CLASS_NewerVersionExists) ||
	    Blueprint->GeneratedClass->ClassGeneratedBy != Blueprint || Blueprint->GeneratedClass->IsEditorOnly())
	{
		UE_LOG(LogTemp, Error, TEXT("%s: Blueprint compilation did not produce a runtime class."), *Asset);
		return false;
	}
	auto APIs = Mod::BlueprintIntegration::ReadAPIs(*Blueprint);
	APIs.Sort([](const FExportedAPI& A, const FExportedAPI& B) { return A.Guid < B.Guid; });
	auto Extensions = Mod::BlueprintIntegration::ReadExtensions(*Blueprint);
	Extensions.Sort([](const FExportedExtension& A, const FExportedExtension& B) { return A.Guid < B.Guid; });
	if (APIs.IsEmpty() && Extensions.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("%s: Configured Blueprint has no Mod declarations."), *Asset);
		return false;
	}
	TArray<TSharedPtr<FJsonValue>> ApiRecords;
	for (const FExportedAPI& API : APIs)
	{
		if (!WriteAPI(API, *Blueprint, Ids, ApiRecords))
		{
			return false;
		}
	}
	auto Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("typeId"), Identity.TypeId);
	Json->SetStringField(TEXT("module"), Owner.ToString());
	Json->SetStringField(TEXT("asset"), Asset);
	Json->SetStringField(TEXT("class"), Blueprint->GeneratedClass->GetPathName());
	TArray<TSharedPtr<FJsonValue>> Superclasses;
	for (const UClass* Superclass = Blueprint->GeneratedClass->GetSuperClass(); Superclass;
	     Superclass = Superclass->GetSuperClass())
	{
		Superclasses.Add(MakeShared<FJsonValueString>(Superclass->GetPathName()));
	}
	Json->SetArrayField(TEXT("superclasses"), MoveTemp(Superclasses));
	Json->SetStringField(TEXT("file"), FPaths::ConvertRelativePathToFull(Filename));
	Json->SetArrayField(TEXT("apis"), MoveTemp(ApiRecords));
	TArray<TSharedPtr<FJsonValue>> ExtensionRecords;
	for (const auto& Entry : Extensions)
	{
		if (!WriteExtension(Entry, *Blueprint, Ids, ExtensionRecords))
		{
			return false;
		}
	}
	if (APIs.IsEmpty() && ExtensionRecords.IsEmpty())
	{
		return true;
	}
	Json->SetArrayField(TEXT("extensions"), MoveTemp(ExtensionRecords));
	Output.Add(MakeShared<FJsonValueObject>(Json));
	return true;
}
} // namespace

namespace Mod::ExportCodeGenerator
{
bool FBlueprintMetadataExporter::Export(const FString& Output, const FString& ScopePath, FString& OutError)
{
	check(IsInGameThread());
	FString Text;
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	TSet<FGuid> Ids;
	TSet<FName> Seen;
	TSet<FString> Files;
	TArray<TSharedPtr<FJsonValue>> ExportedTypes;
	TSet<FName> ExportModules, SelectedPlugins;
	const bool bHasScope = !ScopePath.IsEmpty();
	if (bHasScope)
	{
		TSharedPtr<FJsonObject> Scope;
		const auto ReadNames = [&](const TCHAR* Field, TSet<FName>& Names)
		{
			const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
			if (!Scope->TryGetArrayField(Field, Values))
			{
				return false;
			}
			for (const auto& Value : *Values)
			{
				FString Name;
				if (!Value || !Value->TryGetString(Name) || FName(*Name).IsNone())
				{
					return false;
				}
				Names.Add(FName(*Name));
			}
			return true;
		};
		if (!FFileHelper::LoadFileToString(Text, *ScopePath) ||
		    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Scope) || !Scope ||
		    !ReadNames(TEXT("modules"), ExportModules) || !ReadNames(TEXT("plugins"), SelectedPlugins))
		{
			OutError = FString::Printf(TEXT("Could not read the selected Mod export scope from '%s'."), *ScopePath);
			return false;
		}
	}
	const auto* Plugins = bHasScope ? &SelectedPlugins : nullptr;
	const auto Roots = GetExportContentRoots(Plugins);
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		if (It->IsDirty() &&
		    Roots.ContainsByPredicate([&](const FString& Root) { return It->GetName().StartsWith(Root + TEXT("/")); }))
		{
			OutError = FString::Printf(TEXT("Save the package before exporting Mod metadata: %s."), *It->GetName());
			return false;
		}
	}
	for (const FAssetData& Asset : FindExportCandidates(Registry, Roots, true))
	{
		if (!WriteType(Asset, Registry, Ids, Seen, Files, ExportedTypes, bHasScope ? &ExportModules : nullptr, Plugins))
		{
			OutError = FString::Printf(TEXT("Blueprint metadata export failed for %s. See the Editor log."),
			                           *Asset.GetObjectPathString());
			return false;
		}
	}
	auto Document = MakeShared<FJsonObject>();
	Document->SetStringField(TEXT("format"), TEXT("UMF.BlueprintExports"));
	Document->SetNumberField(TEXT("schemaVersion"), 1);
	Document->SetArrayField(TEXT("types"), MoveTemp(ExportedTypes));
	TArray<FString> SortedFiles = Files.Array();
	SortedFiles.Sort();
	TArray<TSharedPtr<FJsonValue>> Inputs;
	for (const FString& File : SortedFiles)
	{
		Inputs.Add(MakeShared<FJsonValueString>(File));
	}
	Document->SetArrayField(TEXT("inputs"), MoveTemp(Inputs));
	Text.Reset();
	if (!FJsonSerializer::Serialize(Document, TJsonWriterFactory<>::Create(&Text)) ||
	    !FFileHelper::SaveStringToFile(Text, *Output, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("Could not write Blueprint export snapshot '%s'."), *Output);
		return false;
	}
	return true;
}
} // namespace Mod::ExportCodeGenerator
