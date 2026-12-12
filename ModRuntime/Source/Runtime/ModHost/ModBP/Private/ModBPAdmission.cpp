// Copyright (c) 2026 Nelaric Contributors
/** @file ModBPAdmission.cpp
 * @brief Checks Blueprint entries against host types and loaded classes.
 */
#include "ModBPInternal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/BlueprintSupport.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Misc/PackageName.h"
#include "ModBehavior.h"
#include "ModLoader.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace Mod::BP
{
namespace
{
// Registration runs at module load. Resolve UClasses lazily, after UE has
// finished native type registration. Never retain reflection data in globals.
FVisitParents VisitParents = nullptr;
FDescribeClass DescribeClass = nullptr;

bool Equal(const FString& Left, const FString& Right)
{
	return Left.Equals(Right, ESearchCase::CaseSensitive);
}

bool IsPublishedParent(const UClass* Parent, Env::EScope Scope)
{
	if (!IsValid(Parent) || !Parent->HasAnyClassFlags(CLASS_Native) ||
	    Parent->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return false;
	}
	if (Scope == Env::EScope::GameInstance)
	{
		return Parent == UModInstance::StaticClass();
	}
	return Scope == Env::EScope::World && Parent->IsChildOf(UModBehavior::StaticClass()) &&
	       Parent->GetOutermost()->GetFName() == TEXT("/Script/GameExport");
}

// ModLoader publishes its GameInstance events even in games without
// GameExport. Enumerate the actual overrides, including those omitted
// from the manifest. The common binding path checks each signature.
bool DescribeInstance(const UClass* Implementation, FString& Id, FString& Scope, FVisitCallback Visit)
{
	const UClass* Parent = Implementation->GetSuperClass();
	if (Parent != UModInstance::StaticClass())
	{
		return false;
	}
	Id = Parent->GetPathName();
	Scope = TEXT("GameInstance");
	for (const TCHAR* Operation : {TEXT("OnModLoadCompleted"), TEXT("OnModBeforeUnload"), TEXT("OnModRegister"),
	                               TEXT("OnModBind"), TEXT("OnModWorldClosing")})
	{
		const FString Entry = FString(TEXT("Execute")) + Operation;
		if (Implementation->IsFunctionImplementedInScript(FName(*Entry)))
		{
			Visit(Operation, TEXT("umf.lifecycle.v1"), TEXT("Lifecycle"), *Entry);
		}
	}
	return true;
}

bool RegistryMatches(IAssetRegistry& Registry, FName Package, const FString& Entry, const UClass& Parent)
{
	TArray<FAssetData> Assets;
	Registry.GetAssetsByPackageName(Package, Assets, true);
	for (const FAssetData& Asset : Assets)
	{
		if (Asset.IsRedirector())
		{
			return false;
		}
		FString Generated;
		if (Asset.GetTagValue(FBlueprintTags::GeneratedClassPath, Generated))
		{
			Generated = FPackageName::ExportTextPathToObjectPath(Generated);
		}
		else if (Asset.AssetClassPath == UBlueprintGeneratedClass::StaticClass()->GetClassPathName())
		{
			// Cooked registries can name the generated class directly.
			Generated = Asset.GetSoftObjectPath().ToString();
		}
		if (!Equal(Generated, Entry))
		{
			continue;
		}
		FString Direct, Native;
		uint32 Flags = 0;
		Asset.GetTagValue(FBlueprintTags::ClassFlags, Flags);
		return (Flags & (CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_Native)) == 0 &&
		       Asset.GetTagValue(FBlueprintTags::ParentClassPath, Direct) &&
		       Equal(FPackageName::ExportTextPathToObjectPath(Direct), Parent.GetPathName()) &&
		       (!Asset.GetTagValue(FBlueprintTags::NativeParentClassPath, Native) ||
		        Equal(FPackageName::ExportTextPathToObjectPath(Native), Parent.GetPathName()));
	}
	return false;
}

// Registry dependencies are an early rejection filter. Some cooked registries
// omit dependency edges, so an empty list cannot prove isolation.
bool CheckDependencies(IAssetRegistry& Registry, const Loader::FMountedPackage& Package, FName Root, FString& Error)
{
	TSet<FName> Seen;
	TArray<FName> Pending{Root};
	Seen.Add(Root);
	while (!Pending.IsEmpty())
	{
		TArray<FName> Dependencies;
		Registry.GetDependencies(Pending.Pop(), Dependencies);
		for (const FName Name : Dependencies)
		{
			if (Name == TEXT("/Script/CoreUObject") || Name == TEXT("/Script/Engine") ||
			    Name == TEXT("/Script/ModLoader") || Name == TEXT("/Script/GameExport") || Seen.Contains(Name))
			{
				continue;
			}
			if (!Package.PackageNames.Contains(Name))
			{
				Error = TEXT("Unapproved Blueprint package dependency: ") + Name.ToString();
				return false;
			}
			Seen.Add(Name);
			Pending.Add(Name);
		}
	}
	return true;
}

bool AllowFunction(const UFunction& Function, const UClass& Implementation)
{
	const auto* Owner = Cast<UClass>(Function.GetOuter());
	if (!Owner || Function.HasAnyFunctionFlags(FUNC_Net | FUNC_Exec))
	{
		return false;
	}
	if (Owner == &Implementation)
	{
		return !Function.HasAnyFunctionFlags(FUNC_Native);
	}
	if (!Owner->HasAnyClassFlags(CLASS_Native))
	{
		return false;
	}
	if (Owner->GetOutermost()->GetFName() == TEXT("/Script/GameExport"))
	{
		return Owner->IsChildOf(UModBehavior::StaticClass()) &&
		       Function.HasAnyFunctionFlags(FUNC_BlueprintCallable | FUNC_BlueprintPure) &&
		       !Function.HasAnyFunctionFlags(FUNC_Event);
	}
	if (Owner == UModExtensionLibrary::StaticClass() || Owner == UModBehavior::StaticClass())
	{
		return Function.HasAnyFunctionFlags(FUNC_BlueprintCallable);
	}
	// Local arithmetic and string expressions need no game capabilities.
	const FString Path = Owner->GetPathName();
	return Function.HasAllFunctionFlags(FUNC_Static | FUNC_BlueprintPure) &&
	       (Path == TEXT("/Script/Engine.KismetMathLibrary") || Path == TEXT("/Script/Engine.KismetStringLibrary"));
}

bool CheckScriptReferences(UClass& Implementation, FString& Error)
{
	// Inspect UE's resolved script references before creating a receiver.
	// This cannot cover load-time effects or late-bound calls by name.
	for (TFieldIterator<UFunction> It(&Implementation, EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		if (It->HasAnyFunctionFlags(FUNC_Native | FUNC_Net | FUNC_Exec))
		{
			Error = TEXT("Unsupported Blueprint function: ") + It->GetPathName();
			return false;
		}
		for (const auto& Object : It->ScriptAndPropertyObjectReferences)
		{
			if (const UFunction* Target = Cast<UFunction>(Object.Get());
			    Target && !AllowFunction(*Target, Implementation))
			{
				Error = TEXT("Unapproved Blueprint call: ") + Target->GetPathName();
				return false;
			}
		}
	}
	return true;
}
} // namespace

FSDKRegistration::FSDKRegistration(FVisitParents Visit, FDescribeClass Describe)
{
	if (!Visit || !Describe || VisitParents || DescribeClass)
	{
		UE_LOG(LogTemp, Fatal, TEXT("ModBP requires exactly one compiled GameExport catalog."));
	}
	VisitParents = Visit;
	DescribeClass = Describe;
}

FSDKRegistration::~FSDKRegistration()
{
	DescribeClass = nullptr;
	VisitParents = nullptr;
}

UClass* FindParent(const FString& ParentTypeId, Env::EScope Scope)
{
	if (!IsInGameThread() || ParentTypeId.IsEmpty())
	{
		return nullptr;
	}
	if (!VisitParents)
	{
		// Only the built-in parent can be known without the game's catalog.
		// A registered catalog remains authoritative even on a failed lookup.
		UClass* Parent = UModInstance::StaticClass();
		return Scope == Env::EScope::GameInstance && IsPublishedParent(Parent, Scope) &&
		               Equal(ParentTypeId, Parent->GetPathName())
		           ? Parent
		           : nullptr;
	}
	UClass* Result = nullptr;
	int32 Count = 0;
	VisitParents(
	    [&](UClass* Class, const TCHAR* Id)
	    {
		    if (ParentTypeId.Equals(Id, ESearchCase::CaseSensitive))
		    {
			    ++Count;
			    Result = Class;
		    }
	    });
	return Count == 1 && IsPublishedParent(Result, Scope) ? Result : nullptr;
}

bool Matches(const Env::FCallbackDesc& Binding, const FString& Operation, const FString& Signature,
             const FString& Stage)
{
	return Equal(Binding.OperationId, Operation) && Equal(Binding.SignatureId, Signature) &&
	       Equal(Binding.Stage, Stage);
}

bool MatchesOverrides(TConstArrayView<FOverride> Overrides, TConstArrayView<Env::FCallbackDesc> Callbacks)
{
	if (Overrides.Num() != Callbacks.Num())
	{
		return false;
	}
	TSet<int32> Matched;
	for (const auto& Entry : Overrides)
	{
		const auto& Id = Entry.Callback;
		const int32 Index =
		    Callbacks.IndexOfByPredicate([&](const Env::FCallbackDesc& Declared)
		                                 { return Matches(Declared, Id.OperationId, Id.SignatureId, Id.Stage); });
		if (Index == INDEX_NONE || Matched.Contains(Index) || !Entry.Function.IsValid())
		{
			return false;
		}
		Matched.Add(Index);
	}
	return true;
}

bool AdmitEntry(const Loader::FMountedPackage& Package, const Env::FClassDesc& Description, FString& OutError)
{
	const UClass* Parent = FindParent(Description.ParentTypeId, Description.Scope);
	const FString& Entry = Description.Entry;
	FString Asset, ClassName;
	if (!Parent || Package.PackageRoot.IsEmpty() ||
	    !Entry.StartsWith(Package.PackageRoot, ESearchCase::CaseSensitive) ||
	    !Entry.Split(TEXT("."), &Asset, &ClassName) || !FPackageName::IsValidLongPackageName(Asset) ||
	    !Equal(ClassName, FPackageName::GetShortName(Asset) + TEXT("_C")) ||
	    !Package.PackageNames.Contains(FName(*Asset)))
	{
		OutError = TEXT("Unknown SDK parent or noncanonical Blueprint entry: ") + Entry;
		return false;
	}
	auto* Module = FModuleManager::LoadModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry"));
	if (!Module || !RegistryMatches(Module->Get(), FName(*Asset), Entry, *Parent))
	{
		OutError = TEXT("Missing or incompatible Blueprint registry record: ") + Entry;
		return false;
	}
	return CheckDependencies(Module->Get(), Package, FName(*Asset), OutError);
}

bool PrepareClass(const Env::FClassDesc& Description, FPreparedClass& Out, FString& OutError)
{
	const auto* Parent = FindParent(Description.ParentTypeId, Description.Scope);
	if (!Parent)
	{
		OutError = TEXT("Blueprint SDK parent is unavailable: ") + Description.ParentTypeId;
		return false;
	}
	// Only admitted paths reach the loader. Never instantiate an asset to
	// discover whether it belongs to the published SDK.
	TStrongObjectPtr<UClass> Class(LoadClass<UObject>(nullptr, *Description.Entry, nullptr, LOAD_NoRedirects));
	if (!IsValid(Class.Get()) || !Equal(Class->GetPathName(), Description.Entry) || Class->GetSuperClass() != Parent ||
	    !Cast<UBlueprintGeneratedClass>(Class.Get()) ||
	    Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_Native))
	{
		OutError = TEXT("Blueprint does not directly extend its declared SDK parent: ") + Description.Entry;
		return false;
	}
	if (!CheckScriptReferences(*Class.Get(), OutError))
	{
		return false;
	}
	FString Id, Scope;
	TArray<FOverride> Bindings;
	const FDescribeClass Describe = DescribeClass ? DescribeClass : &DescribeInstance;
	const bool bDescribed =
	    Describe(Class.Get(), Id, Scope,
	             [&](const TCHAR* Operation, const TCHAR* Signature, const TCHAR* Stage, const TCHAR* Entry)
	             {
		             FOverride& Override = Bindings.AddDefaulted_GetRef();
		             Override.Callback = {Operation, Signature, Stage};
		             const FName Name(Entry);
		             UFunction* Function = Class->FindFunctionByName(Name);
		             const UFunction* Published = Parent->FindFunctionByName(Name);
		             if (Function && Published && Function->GetOuter() == Class.Get() &&
		                 Function->GetSuperFunction() == Published && Function->IsSignatureCompatibleWith(Published) &&
		                 (Name == GET_FUNCTION_NAME_CHECKED(UModInstance, ExecuteOnModLoadCompleted) ||
		                  (Function->NumParms == 0 && Function->ParmsSize == 0)))
		             {
			             Override.Function = Function;
		             }
	             });
	const TCHAR* Expected = Description.Scope == Env::EScope::GameInstance ? TEXT("GameInstance") : TEXT("World");
	if (!bDescribed || !Equal(Id, Description.ParentTypeId) || !Scope.Equals(Expected, ESearchCase::CaseSensitive) ||
	    !MatchesOverrides(Bindings, Description.Callbacks))
	{
		OutError = TEXT("Blueprint overrides disagree with the published SDK or package: ") + Description.ClassId;
		return false;
	}
	Out.Description = Description;
	Out.Class = MoveTemp(Class);
	Out.Overrides = MoveTemp(Bindings);
	return true;
}
} // namespace Mod::BP
