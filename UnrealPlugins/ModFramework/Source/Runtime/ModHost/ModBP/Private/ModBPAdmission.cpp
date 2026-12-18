// Copyright (c) 2026 Nelaric Contributors
// Compare package claims to the compiled GameExport catalog and the actual UE class.
#include "ModBPInternal.h"
#include "ModServiceLibrary.h"
#include "ModReflectedService.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/BlueprintSupport.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Misc/PackageName.h"
#include "ModBehavior.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace Mod::BP
{
namespace
{
bool Equal(const FString& Left, const FString& Right)
{
	return Left.Equals(Right, ESearchCase::CaseSensitive);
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
bool CheckDependencies(IAssetRegistry& Registry, const Env::FProgramAssets& Package, FName Root, FString& Error)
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
			    Name == TEXT("/Script/ModEnv") || Name == TEXT("/Script/GameExport") || Seen.Contains(Name))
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
	if (Owner == UModExtensionLibrary::StaticClass() || Owner == UModBehavior::StaticClass() ||
	    Owner == UModServiceLibrary::StaticClass() || Owner == UModServiceRequest::StaticClass() ||
	    Owner == UModServiceCompletion::StaticClass())
	{
		return Function.HasAnyFunctionFlags(FUNC_BlueprintCallable);
	}
	// Blueprint's generated async task checks the request proxy before binding its delegates.
	if (Owner->GetPathName() == TEXT("/Script/Engine.KismetSystemLibrary") && Function.GetFName() == TEXT("IsValid") &&
	    Function.HasAllFunctionFlags(FUNC_Static | FUNC_BlueprintPure))
	{
		return true;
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

bool AdmitEntry(const Env::FProgramAssets& Package, const Env::FClassDesc& Description, FString& OutError)
{
	const UClass* Parent = Env::FindParent(Description.ParentTypeId, Description.Scope);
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
	const auto* Parent = Env::FindParent(Description.ParentTypeId, Description.Scope);
	if (!Parent)
	{
		OutError = TEXT("Blueprint SDK parent is unavailable: ") + Description.ParentTypeId;
		return false;
	}
	// Only admitted paths reach the loader. Never instantiate an asset to
	// discover whether it belongs to the published SDK.
	TStrongObjectPtr<UClass> Class(LoadClass<UObject>(nullptr, *Description.Entry, nullptr, LOAD_NoRedirects));
	if (!IsValid(Class.Get()) || !Equal(Class->GetPathName(), Description.Entry) || Class->GetSuperClass() != Parent ||
	    !Cast<UBlueprintGeneratedClass>(Class.Get()))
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
	const bool bDescribed = Env::DescribeImplementation(
	    Class.Get(), Id, Scope,
	    [&](const TCHAR* Operation, const TCHAR* Signature, const TCHAR* Stage, const TCHAR* Entry)
	    {
		    FOverride& Override = Bindings.AddDefaulted_GetRef();
		    Override.Callback = {Operation, Signature, Stage};
		    const FName Name(Entry);
		    UFunction* Function = Class->FindFunctionByName(Name);
		    const UFunction* Published = Parent->FindFunctionByName(Name);
		    if (Function && Published && Function->GetOuter() == Class.Get() &&
		        Function->GetSuperFunction() == Published && Function->IsSignatureCompatibleWith(Published) &&
		        Function->NumParms == Published->NumParms && Function->ParmsSize == Published->ParmsSize)
		    {
			    Override.Function = Function;
		    }
	    });
	const TCHAR* ExpectedScope = Description.Scope == Env::EScope::GameInstance ? TEXT("GameInstance") : TEXT("World");
	if (!bDescribed || !Equal(Id, Description.ParentTypeId) ||
	    !Scope.Equals(ExpectedScope, ESearchCase::CaseSensitive) || !MatchesOverrides(Bindings, Description.Callbacks))
	{
		OutError = TEXT("Blueprint overrides disagree with the published SDK or package: ") + Description.ClassId;
		return false;
	}
	for (const auto& Service : Description.Services)
	{
		Env::FServiceDesc Actual;
		FString Namespace, Local;
		Service->TypeId.Split(TEXT("."), &Namespace, &Local);
		for (const auto& Expected : Service->Methods)
		{
			const UFunction* Function =
			    Class->FindFunctionByName(FName(*Expected.Name), EIncludeSuperFlag::ExcludeSuper);
			Env::FOperationDesc Method;
			if (!Function || !Env::Reflection::DescribeFunction(*Function, Namespace, Actual, Method, &Env::ViewType) ||
			    !Method.Name.Equals(Expected.Name, ESearchCase::CaseSensitive) || Method.Result != Expected.Result ||
			    Method.Inputs.Num() != Expected.Inputs.Num())
			{
				OutError = TEXT("Invalid Blueprint service implementation: ") + Expected.Name;
				return false;
			}
			for (int32 Index = 0; Index < Method.Inputs.Num(); ++Index)
			{
				if (!Method.Inputs[Index].Type.Equals(Expected.Inputs[Index].Type, ESearchCase::CaseSensitive))
				{
					OutError = TEXT("Invalid Blueprint service input: ") + Expected.Name;
					return false;
				}
			}
		}
		for (const auto& Type : Actual.Types)
		{
			const auto* Expected = Service->FindType(Type.Id);
			if (!Expected || Type.Fields.Num() != Expected->Fields.Num() ||
			    !Type.Enumerators.OrderIndependentCompareEqual(Expected->Enumerators))
			{
				OutError = TEXT("Invalid Blueprint service record: ") + Type.Id;
				return false;
			}
			for (int32 Index = 0; Index < Type.Fields.Num(); ++Index)
			{
				if (Expected->Fields[Index].Type != Type.Fields[Index].Type)
				{
					OutError = TEXT("Invalid Blueprint service field: ") + Type.Id;
					return false;
				}
			}
		}
	}
	Out.Description = Description;
	Out.Class = MoveTemp(Class);
	Out.Overrides = MoveTemp(Bindings);
	return true;
}
} // namespace Mod::BP
