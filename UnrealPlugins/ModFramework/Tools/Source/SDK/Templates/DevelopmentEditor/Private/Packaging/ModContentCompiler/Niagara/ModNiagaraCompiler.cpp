// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraCompiler.cpp
 * @brief Prepares Niagara VM bindings and resolves GPU programs.
 */
#include "ModNiagaraCompiler.h"

#include "Material/ModMaterialRoots.h"
#include "ModPortableContent.h"
#include "Niagara/ModNiagaraProgram.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Containers/Map.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/CoreMisc.h"
#include "Modules/ModuleManager.h"
#include "UObject/EnumProperty.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
namespace NiagaraCompilation
{
// Niagara is optional. Read its reflected schema without linking the
// plugin, relying on native member offsets or loading any extra modules.
struct FFields
{
	const UStruct* Type = nullptr;
	const void* Data = nullptr;
	const UObject* Object = nullptr;

	template <typename T> const T* Find(FName Key) const
	{
		return Type && Data ? FindFProperty<T>(Type, Key) : nullptr;
	}

	const void* Address(const FProperty& Field) const
	{
		return Object ? Field.ContainerPtrToValuePtr<void>(Object) : Field.ContainerPtrToValuePtr<void>(Data);
	}

	FFields Child(FName Key) const
	{
		const auto* Field = Find<FStructProperty>(Key);
		return Field ? FFields{Field->Struct, Address(*Field)} : FFields{};
	}

	int32 Integer(FName Key) const
	{
		const auto* Field = Find<FIntProperty>(Key);
		return Field ? Field->GetPropertyValue(Address(*Field)) : INDEX_NONE;
	}

	FName Name(FName Key) const
	{
		const auto* Field = Find<FNameProperty>(Key);
		return Field ? Field->GetPropertyValue(Address(*Field)) : NAME_None;
	}

	UObject* Reference(FName Key) const
	{
		const auto* Field = Find<FObjectProperty>(Key);
		return Field ? Field->GetObjectPropertyValue(Address(*Field)) : nullptr;
	}

	FString EnumName(FName Key) const
	{
		const auto* Field = Find<FEnumProperty>(Key);
		if (!Field || !Field->GetEnum() || !Field->GetUnderlyingProperty())
		{
			return {};
		}
		const uint64 Value = Field->GetUnderlyingProperty()->GetUnsignedIntPropertyValue(Address(*Field));
		return Field->GetEnum()->GetNameStringByValue(int64(Value));
	}
};

/// Read-only view of a reflected array. Missing fields are not empty arrays.
struct FValues
{
	const FArrayProperty* Field;
	const void* Data;

	FValues(const FFields& Owner, FName Key)
	    : Field(Owner.Find<FArrayProperty>(Key)), Data(Field ? Owner.Address(*Field) : nullptr)
	{
	}

	int32 Num() const
	{
		return Data ? FScriptArrayHelper(Field, Data).Num() : INDEX_NONE;
	}

	FFields At(int32 Index) const
	{
		const auto* Item = Field ? CastField<FStructProperty>(Field->Inner) : nullptr;
		if (!Item || Index < 0 || Index >= Num())
		{
			return {};
		}
		return {Item->Struct, FScriptArrayHelper(Field, Data).GetRawPtr(Index)};
	}

	UObject* Reference(int32 Index) const
	{
		const auto* Item = Field ? CastField<FObjectProperty>(Field->Inner) : nullptr;
		if (!Item || Index < 0 || Index >= Num())
		{
			return nullptr;
		}
		return Item->GetObjectPropertyValue(FScriptArrayHelper(Field, Data).GetRawPtr(Index));
	}
};

// AddScriptParams expects the editor defaults and resolved interfaces
// to match the compiled program. Check before entering its native checks.
bool ValidateInputs(const FFields& Script, FString& Error)
{
	const FFields VM = Script.Child(TEXT("CachedScriptVM"));
	const FValues Interfaces(VM, TEXT("DataInterfaceInfo"));
	const FValues Resolved(Script, TEXT("ResolvedDataInterfaces"));
	const int32 ObjectCount = FValues(VM, TEXT("UObjectInfos")).Num();
	if (Interfaces.Num() < 0 || Interfaces.Num() != Resolved.Num() ||
	    Interfaces.Num() != FValues(Script, TEXT("CachedDefaultDataInterfaces")).Num() || ObjectCount < 0 ||
	    ObjectCount != FValues(Script, TEXT("CachedDefaultUObjects")).Num())
	{
		Error = TEXT("Niagara VM inputs disagree with the resolved data interfaces or object defaults.");
		return false;
	}
	const FString Status = VM.EnumName(TEXT("LastCompileStatus"));
	const FString Usage = Script.EnumName(TEXT("Usage"));
	if (Status.IsEmpty() || Usage.IsEmpty() || Status == TEXT("NCS_Error"))
	{
		Error = TEXT("Missing or invalid Niagara VM compilation state.");
		return false;
	}
	// CPU emitters can own unused GPU script objects. Only a completed
	// compute program may claim the shader stream in a cooked export.
	if (Usage == TEXT("ParticleGPUComputeScript") && Status != TEXT("NCS_Unknown") && Status != TEXT("NCS_UpToDate") &&
	    Status != TEXT("NCS_UpToDateWithWarnings") && Status != TEXT("NCS_ComputeUpToDateWithWarnings"))
	{
		Error = TEXT("Niagara GPU compilation did not complete.");
		return false;
	}
	const int32 Pointers = VM.Integer(TEXT("NumUserPtrs"));
	for (int32 Index = 0; Index < Interfaces.Num(); ++Index)
	{
		const FFields Info = Interfaces.At(Index);
		const FFields Binding = Resolved.At(Index);
		const UClass* Type = Cast<UClass>(Info.Child(TEXT("Type")).Reference(TEXT("ClassStructOrEnum")));
		const UObject* Instance = Binding.Reference(TEXT("ResolvedDataInterface"));
		const FName CompileName = Binding.Name(TEXT("CompileName"));
		const int32 Pointer = Info.Integer(TEXT("UserPtrIdx"));
		if (!IsValid(Type) || !IsValid(Instance) || !Instance->IsA(Type) || IsEditorOnlyObject(Instance) ||
		    Instance->HasAnyFlags(RF_Transient) || (!CompileName.IsNone() && CompileName != Info.Name(TEXT("Name"))) ||
		    Binding.Integer(TEXT("UserPtrIdx")) != Pointer ||
		    (Pointer != INDEX_NONE && (Pointer < 0 || Pointer >= Pointers)))
		{
			Error = FString::Printf(TEXT("Invalid resolved Niagara data interface at VM slot %d."), Index);
			return false;
		}
	}
	return true;
}

bool IndexStore(const FFields& Store, TMultiMap<FName, int32>& Out)
{
	const FValues Variables(Store, TEXT("SortedParameterOffsets"));
	const int32 DataSize = FValues(Store, TEXT("ParameterData")).Num();
	const int32 Interfaces = FValues(Store, TEXT("DataInterfaces")).Num();
	const int32 Objects = FValues(Store, TEXT("UObjects")).Num();
	if (Variables.Num() < 0 || DataSize < 0 || Interfaces < 0 || Objects < 0)
	{
		return false;
	}
	// Values use byte offsets. Object and interface variables instead
	// use indices into separate arrays, and can share a numeric offset.
	const int32 Limit = FMath::Max3(DataSize, Interfaces, Objects);
	for (int32 Index = 0; Index < Variables.Num(); ++Index)
	{
		const FFields Variable = Variables.At(Index);
		const FName Key = Variable.Name(TEXT("Name"));
		const int32 Offset = Variable.Integer(TEXT("Offset"));
		if (Key.IsNone() || Offset < 0 || Offset >= Limit)
		{
			return false;
		}
		Out.Add(Key, Offset);
	}
	return true;
}

bool ValidateExecutionStore(const FFields& Script, FString& Error)
{
	const FFields Store = Script.Child(TEXT("ScriptExecutionParamStore"));
	const FValues Interfaces(Store, TEXT("DataInterfaces"));
	const FValues Resolved(Script, TEXT("ResolvedDataInterfaces"));
	if (Interfaces.Num() < 0 || Interfaces.Num() != Resolved.Num())
	{
		Error = FString::Printf(TEXT("Niagara execution store has %d data interfaces for %d resolved VM slots."),
		                        Interfaces.Num(), Resolved.Num());
		return false;
	}
	for (int32 Index = 0; Index < Interfaces.Num(); ++Index)
	{
		const UObject* Instance = Interfaces.Reference(Index);
		if (!Instance || Instance != Resolved.At(Index).Reference(TEXT("ResolvedDataInterface")))
		{
			Error = FString::Printf(TEXT("Niagara execution data interface differs at VM slot %d."), Index);
			return false;
		}
	}

	const FValues Bindings(Script, TEXT("ScriptExecutionBoundParameters"));
	const int32 Size = Store.Integer(TEXT("ParameterSize"));
	TMultiMap<FName, int32> Source, Destination;
	if (Size < 0 || Size > FValues(Store, TEXT("ParameterData")).Num() || Bindings.Num() < 0 ||
	    !IndexStore(Script.Child(TEXT("RapidIterationParameters")), Source) || !IndexStore(Store, Destination))
	{
		Error = TEXT("Invalid Niagara execution parameter layout.");
		return false;
	}
	// Several parameter writes may resolve to the same object. Look up
	// each destination by variable name rather than by compilation index.
	const FValues Objects(Store, TEXT("UObjects"));
	const FValues Writes(Script, TEXT("ResolvedUObjectInfos"));
	if (Writes.Num() < 0)
	{
		Error = TEXT("Missing Niagara object binding schema.");
		return false;
	}
	for (int32 Index = 0; Index < Writes.Num(); ++Index)
	{
		const FFields Write = Writes.At(Index);
		const FName Key = Write.Child(TEXT("ResolvedVariable")).Name(TEXT("Name"));
		const UObject* Object = Write.Reference(TEXT("Object"));
		const int32* Slot = Destination.Find(Key);
		if (!Slot || *Slot >= Objects.Num() || Objects.Reference(*Slot) != Object ||
		    (Object && (!IsValid(Object) || Object->HasAnyFlags(RF_Transient) || IsEditorOnlyObject(Object))))
		{
			Error = FString::Printf(TEXT("Invalid Niagara object binding at write %d."), Index);
			return false;
		}
	}
	for (int32 Index = 0; Index < Bindings.Num(); ++Index)
	{
		const FFields Binding = Bindings.At(Index);
		const FName Key = Binding.Child(TEXT("Parameter")).Name(TEXT("Name"));
		if (!Source.FindPair(Key, Binding.Integer(TEXT("SrcOffset"))) ||
		    !Destination.FindPair(Key, Binding.Integer(TEXT("DestOffset"))))
		{
			Error = FString::Printf(TEXT("Invalid Niagara rapid iteration binding at index %d."), Index);
			return false;
		}
	}
	return true;
}

TArray<FAssetData> Candidates(const UObject& System)
{
	const TArray<FString> Roots = ModContent::MaterialIR::TemplateRoots();
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	Registry.ScanPathsSynchronous(Roots, false);
	FARFilter Filter;
	Filter.ClassPaths.Add(System.GetClass()->GetClassPathName());
	for (const FString& Root : Roots)
	{
		Filter.PackagePaths.Add(FName(*Root));
	}
	Filter.bRecursivePaths = true;
	Filter.bIncludeOnlyOnDiskAssets = true;
	Filter.WithoutPackageFlags = PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer | PKG_NotExternallyReferenceable |
	                             PKG_TransientFlags | PKG_PlayInEditor;
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	Assets.RemoveAll(
	    [&](const FAssetData& Asset)
	    {
		    return Asset.AssetName != System.GetFName() || !Asset.IsTopLevelAsset() || Asset.IsRedirector() ||
		           !ModContent::MaterialIR::IsTemplatePackage(Asset.PackageName.ToString(), Roots);
	    });
	Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });
	return Assets;
}

UObject* FindScript(UObject& Candidate, const FString& RelativePath)
{
	// OnAssetLoaded may leave compilation pending. Only finish the
	// system's VM pass. Never initiate target shader compilation.
	FObjectSaveContextData Context;
	Context.Object = &Candidate;
	Context.OriginalPackageFlags = Candidate.GetPackage()->GetPackageFlags();
	Context.ObjectSaveContextPhase = EObjectSaveContextPhase::PreSave;
	Candidate.PreSave(FObjectPreSaveContext(Context));

	TArray<FString> Parts;
	RelativePath.ParseIntoArray(Parts, TEXT("."), false);
	UObject* Found = &Candidate;
	for (const FString& Part : Parts)
	{
		Found = StaticFindObjectFast(UObject::StaticClass(), Found, FName(*Part));
		if (!IsValid(Found))
		{
			return nullptr;
		}
	}
	return Found;
}

bool SameCompilation(UObject& Source, UObject& Candidate)
{
	if (Source.GetClass() != Candidate.GetClass())
	{
		return false;
	}

	// Compare the complete editor data before reducing it to the
	// target-neutral selector. This includes ordered dependency hashes,
	// defines, additional variables, script versions and compile flags.
	const auto* Id = FindFProperty<FStructProperty>(Source.GetClass(), TEXT("CachedScriptVMId"));
	return Id && Id->Identical(Id->ContainerPtrToValuePtr<void>(&Source), Id->ContainerPtrToValuePtr<void>(&Candidate),
	                           PPF_None);
}

bool MatchProgram(UObject& Object, UObject& System, ModContent::FResourceSlot& Slot, FString& Error)
{
	using namespace ModContent::NiagaraIR;
	TArray<uint8> SourceBytes;
	FProgram Source;
	if (!Capture(System, Object, SourceBytes) || !Decode(SourceBytes, Source))
	{
		Error = TEXT("Cannot capture Niagara GPU compilation and binding data for ") + Object.GetPathName();
		return false;
	}

	const auto Assets = Candidates(System);
	if (Assets.Num() > 32)
	{
		Error = TEXT("Too many same-name host Niagara systems for ") + System.GetPathName();
		return false;
	}
	for (const FAssetData& Asset : Assets)
	{
		UObject* Candidate = Asset.GetAsset();
		if (!IsValid(Candidate) || Candidate->GetClass() != System.GetClass() ||
		    Candidate->GetPathName() != Asset.GetObjectPathString() || Candidate->GetPackage()->IsDirty() ||
		    Candidate->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad | RF_Transient))
		{
			continue;
		}
		UObject* Script = FindScript(*Candidate, Source.Script);
		ModContent::FResourceSlot Result;
		FProgram Template;
		if (Script && SameCompilation(Object, *Script) && Capture(*Candidate, *Script, Result.Input) &&
		    Decode(Result.Input, Template) && Template.Script == Source.Script &&
		    Template.BaseHash == Source.BaseHash && Template.CompilerVersion == Source.CompilerVersion &&
		    Template.Bindings == Source.Bindings)
		{
			Result.Kind = TEXT("NiagaraGPU");
			Result.Version = 1;
			Slot = MoveTemp(Result);
			return true;
		}
	}

	Error = Assets.IsEmpty() ? TEXT("No installed Niagara system template for ")
	                         : TEXT("No host Niagara script has matching compilation, dependencies and bindings for ");
	Error += Object.GetPathName();
	return false;
}
} // namespace NiagaraCompilation

bool PrepareNiagaraPackage(UPackage& Package, FObjectSaveContextData& Context, FString& Error)
{
	using namespace NiagaraCompilation;
	if (!IsInGameThread() || !Package.GetName().StartsWith(TEXT("/Mod_"), ESearchCase::CaseSensitive))
	{
		Error = TEXT("Niagara preparation requires a migrated package on the game thread.");
		return false;
	}
	UPackage* Module = FindPackage(nullptr, TEXT("/Script/Niagara"));
	if (!Module)
	{
		return true;
	}
	const UClass* System = FindObjectFast<UClass>(Module, TEXT("NiagaraSystem"));
	const UClass* Emitter = FindObjectFast<UClass>(Module, TEXT("NiagaraEmitter"));
	const UClass* Script = FindObjectFast<UClass>(Module, TEXT("NiagaraScript"));
	// System compilation can replace emitter children and resolve new
	// interfaces. Refresh the local inventory after each owner pass.
	TArray<UObject*> Inventory;
	bool bRefresh = true;
	for (const UClass* Type : {System, Emitter, Script})
	{
		if (!Type)
		{
			continue;
		}
		if (bRefresh)
		{
			Inventory.Reset();
			GetObjectsWithPackage(&Package, Inventory, true, RF_Transient | RF_ClassDefaultObject);
			bRefresh = false;
		}
		auto Objects =
		    Inventory.FilterByPredicate([&](const UObject* Object) { return IsValid(Object) && Object->IsA(Type); });
		Objects.Sort([](const UObject& A, const UObject& B)
		             { return A.GetPathName().Compare(B.GetPathName(), ESearchCase::CaseSensitive) < 0; });
		for (UObject* Object : Objects)
		{
			if (!IsValid(Object) || Object->GetPackage() != &Package || IsEditorOnlyObject(Object))
			{
				continue;
			}
			if (!Context.TargetPlatform || !Context.TargetPlatform->RequiresCookedData())
			{
				Error = TEXT("Niagara preparation requires a migrated package and game serialization context.");
				return false;
			}
			const FFields Fields{Object->GetClass(), Object, Object};
			if (Type == Script && !ValidateInputs(Fields, Error))
			{
				Error = Object->GetPathName() + TEXT(": ") + Error;
				return false;
			}
			// The public save hook populates the persistent execution store,
			// distinct from the transient stores used for editor previews.
			FObjectSaveContextData Save(Context);
			Save.Object = Object;
			Save.ObjectSaveContextPhase = EObjectSaveContextPhase::PreSave;
			Object->PreSave(FObjectPreSaveContext(Save));
			bRefresh = true;
			if (Type == Script && !ValidateExecutionStore(Fields, Error))
			{
				Error = Object->GetPathName() + TEXT(": ") + Error;
				return false;
			}
		}
	}
	return true;
}

bool CompileNiagaraProgram(UObject& Object, ModContent::FResourceSlot& Slot, bool& bRequiresProgram, FString& Error)
{
	using namespace NiagaraCompilation;
	bRequiresProgram = false;
	if (Object.GetClass()->GetFName() != TEXT("NiagaraScript") ||
	    Object.GetClass()->GetPathName() != TEXT("/Script/Niagara.NiagaraScript"))
	{
		return true;
	}
	const FFields Script{Object.GetClass(), &Object, &Object};
	if (Script.EnumName(TEXT("Usage")) != TEXT("ParticleGPUComputeScript") ||
	    Script.Child(TEXT("CachedScriptVM")).EnumName(TEXT("LastCompileStatus")) == TEXT("NCS_Unknown"))
	{
		return true;
	}
	UObject* System = Object.GetOuter();
	while (System && System->GetOuter() && System->GetOuter() != Object.GetOutermost())
	{
		System = System->GetOuter();
	}
	if (!IsValid(System) || System->GetClass()->GetPathName() != TEXT("/Script/Niagara.NiagaraSystem"))
	{
		Error = TEXT("Niagara GPU script requires an owning system: ") + Object.GetPathName();
		return false;
	}
	if (!MatchProgram(Object, *System, Slot, Error))
	{
		return false;
	}
	bRequiresProgram = true;
	return true;
}
} // namespace Mod::Editor
