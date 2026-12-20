// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableArchive.cpp
 * @brief Serializes tagged exports with package-local symbols and deferred resource slots.
 * @details Only the editor touches live objects. Package and resource builders receive no process addresses.
 */
#include "ModPortableArchive.h"

#include "Animation/ModAnimationCompiler.h"
#include "ModPortableAdapters.h"
#include "Niagara/ModNiagaraCompiler.h"
#include "PerPlatform/ModPerPlatformCompiler.h"
#include "RigVM/ModRigVMCompiler.h"

#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"
#include "AssetRegistry/AssetBundleData.h"
#include "Engine/AssetUserData.h"
#include "HAL/PlatformProperties.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CoreMisc.h"
#include "Misc/PackageName.h"
#include "Serialization/ArchiveSavePackageDataBuffer.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/CustomVersion.h"
#include "Sound/SoundCue.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Class.h"
#include "UObject/LazyObjectPtr.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "WorldPartition/HLOD/HLODLayer.h"

namespace Mod::Editor
{
namespace
{
using namespace ModContent;

/// Distinguishes deliberate stripping from a broken structural reference.
enum class EObjectRealm : uint8
{
	Visiting,
	Game,
	Stripped,
	ExcludedParent,
	Optional,
	Invalid
};

/// Memoizes only the structural edges used by the game loader.
/// Serialized properties may form cycles and are harvested separately.
class FGameRealm
{
public:
	EObjectRealm Classify(const UObject* Object)
	{
		if (!IsValid(Object) || Object->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed))
		{
			return EObjectRealm::Invalid;
		}
		if (const EObjectRealm* Existing = Realms.Find(Object))
		{
			return *Existing == EObjectRealm::Visiting ? EObjectRealm::Invalid : *Existing;
		}

		// The intrinsic class, package and default objects form cycles.
		// UE treats CoreUObject as the base of the inclusion graph.
		if (Object->GetPackage() == UObject::StaticClass()->GetPackage())
		{
			return EObjectRealm::Game;
		}
		Realms.Add(Object, EObjectRealm::Visiting);
		const EObjectRealm Result = Inspect(*Object);
		// Recursive calls can reallocate the map.
		Realms.FindChecked(Object) = Result;
		return Result;
	}

private:
	EObjectRealm Inspect(const UObject& Object)
	{
		const UClass* Class = Object.GetClass();
		if (Class->HasAnyClassFlags(CLASS_Optional))
		{
			return EObjectRealm::Optional;
		}
		if ((!Object.IsNative() && Object.HasAnyFlags(RF_Transient)) || Object.HasAnyFlags(RF_NewerVersionExists) ||
		    IsEditorOnlyObject(&Object, false))
		{
			return EObjectRealm::Stripped;
		}
		// Runtime assets can carry editor extensions in their ordinary
		// AssetUserData array. Only the attachment belongs to the editor.
		// Keep game-side user data and reject other broken class links.
		if (Object.IsA<UAssetUserData>() &&
		    Class->GetPackage()->HasAnyPackageFlags(PKG_EditorOnly | PKG_Developer | PKG_UncookedOnly))
		{
			return EObjectRealm::Stripped;
		}
		if (const UPackage* Package = Cast<UPackage>(&Object))
		{
			return Package->HasAnyPackageFlags(PKG_EditorOnly | PKG_Developer | PKG_UncookedOnly | PKG_PlayInEditor)
			           ? EObjectRealm::Stripped
			           : EObjectRealm::Game;
		}

		// A default object follows its class even when instances cannot
		// be constructed directly or override the load predicates.
		if (!Object.HasAnyFlags(RF_ClassDefaultObject) &&
		    (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
		     (!Object.NeedsLoadForClient() && !Object.NeedsLoadForServer())))
		{
			return EObjectRealm::Stripped;
		}

		// A Blueprint can own public editor helpers whose own load flags
		// allow the game. Its generated class has the package as its outer
		// and remains eligible independently of the authoring object.
		EObjectRealm Result = Classify(Object.GetOuter());
		if (Result == EObjectRealm::Game)
		{
			Result = Classify(Class);
		}
		if (Result == EObjectRealm::Game)
		{
			const auto* Struct = Cast<UStruct>(&Object);
			if (Struct && Struct->GetSuperStruct())
			{
				Result = Classify(Struct->GetSuperStruct());
			}
		}
		if (Result == EObjectRealm::Game)
		{
			if (const UObject* Template = Object.GetArchetype())
			{
				Result = Classify(Template);
			}
		}
		// Such an object can be ignored as an incidental public root.
		// A non-editor field that actually needs it cannot be linked.
		return Result == EObjectRealm::Stripped ? EObjectRealm::ExcludedParent : Result;
	}

	TMap<const UObject*, EObjectRealm> Realms;
};

// UE creates sequence evaluation data in PreSave, including for animations
// nested under a generated widget class. Save only migrated game instances.
bool PrepareMovieSceneSequences(UPackage& Package, const FObjectSaveContextData& Context, FString& Error)
{
	const UClass* SequenceClass = FindObject<UClass>(nullptr, TEXT("/Script/MovieScene.MovieSceneSequence"));
	if (!SequenceClass)
	{
		return true;
	}

	// PreSave can create subobjects and optimize tracks. Leave the object hash
	// traversal before dispatching it, and rebuild the export set afterwards.
	TArray<UObject*> Sequences;
	ForEachObjectWithPackage(
	    &Package,
	    [&](UObject* Object)
	    {
		    if (Object->IsA(SequenceClass) && Object->GetPackage() == &Package)
		    {
			    Sequences.Add(Object);
		    }
		    return true;
	    },
	    true, RF_Transient | RF_ClassDefaultObject | RF_ArchetypeObject, EInternalObjectFlags::Garbage);
	if (Sequences.IsEmpty())
	{
		return true;
	}

	const auto* Compiled = FindFProperty<FObjectPropertyBase>(SequenceClass, TEXT("CompiledData"));
	if (!Compiled || !Context.TargetPlatform || !Context.TargetPlatform->RequiresCookedData())
	{
		Error = TEXT("Cannot prepare MovieScene data with the installed game schema for ") + Package.GetName();
		return false;
	}
	FGameRealm Realm;
	Sequences.Sort([](const UObject& A, const UObject& B)
	               { return A.GetPathName().Compare(B.GetPathName(), ESearchCase::CaseSensitive) < 0; });
	for (UObject* Sequence : Sequences)
	{
		if (Realm.Classify(Sequence) != EObjectRealm::Game)
		{
			continue;
		}
		FObjectSaveContextData Save(Context);
		Save.Object = Sequence;
		Save.ObjectSaveContextPhase = EObjectSaveContextPhase::PreSave;
		Sequence->PreSave(FObjectPreSaveContext(Save));
		const UObject* Data = Compiled->GetObjectPropertyValue_InContainer(Sequence);
		if (!IsValid(Data) || Data->GetOuter() != Sequence || Realm.Classify(Data) != EObjectRealm::Game)
		{
			Error = TEXT("Missing compiled MovieScene data for ") + Sequence->GetPathName();
			return false;
		}
	}
	return true;
}

/// Keeps an append-only export work queue. Forward and cyclic references share the same symbol.
class FPackageSymbols
{
public:
	explicit FPackageSymbols(UPackage& InRoot) : Root(InRoot)
	{
		Package.PackageName = Root.GetName();
		Package.PackageFlags =
		    PKG_Cooked | PKG_FilterEditorOnly | (Root.GetPackageFlags() & (PKG_ContainsMap | PKG_ContainsScript));
	}

	void QueueRoots()
	{
		TArray<UObject*> Roots;
		// Blueprint compilation can leave public, discarded script structs in
		// the package until GC. They are not roots. A live serialized field
		// that still points to one must pass the usual reference checks.
		GetObjectsWithPackage(&Root, Roots, true, RF_Transient, EInternalObjectFlags::Garbage);
		// Nested default subobjects can independently carry RF_Public.
		// RF_Standalone only identifies a root at the package boundary.
		Roots.RemoveAll(
		    [this](const UObject* Object)
		    {
			    return !Object->HasAnyFlags(RF_Public) &&
			           (Object->GetOuter() != &Root || (!Object->HasAnyFlags(RF_Standalone) && !Object->IsAsset()));
		    });
		Roots.Sort([](const UObject& A, const UObject& B)
		           { return A.GetPathName().Compare(B.GetPathName(), ESearchCase::CaseSensitive) < 0; });
		for (UObject* Object : Roots)
		{
			Reference(Object);
		}
	}

	int32 Name(FName Value)
	{
		const FNameEntryId Id = Value.GetDisplayIndex();
		if (const int32* Found = Names.Find(Id))
		{
			return *Found;
		}
		return Names.Add(Id, Package.Names.Add(Value.GetPlainNameString()));
	}

	int32 Reference(UObject* Object, bool bRuntimeField = false)
	{
		if (!Object || Object == &Root)
		{
			return 0;
		}
		if (const int32* Found = Objects.Find(Object))
		{
			return *Found;
		}
		// Exclusions are cached independently of the symbol table. An
		// optional root skipped earlier must still fail a game field.
		const EObjectRealm Realm = Filter.Classify(Object);
		if (Realm != EObjectRealm::Game)
		{
			if (Realm == EObjectRealm::Invalid)
			{
				Error = TEXT("Invalid or cyclic object dependency in ") + Root.GetName();
			}
			else if (bRuntimeField && Realm == EObjectRealm::Optional)
			{
				Error = TEXT("Runtime reference to optional object ") + Object->GetPathName();
			}
			else if (bRuntimeField && Realm == EObjectRealm::ExcludedParent)
			{
				Error = TEXT("Runtime reference has a stripped class, outer or template: ") + Object->GetPathName();
			}
			return 0;
		}
		if (Object->GetPackage() == &Root)
		{
			return Objects.Add(Object, Queue.Add(Object) + 1);
		}

		// Each import is an object in its own outer. Preserve the class's package separately
		// from the package owning the instance (including generated classes in other Mods).
		const int32 Outer = Reference(Object->GetOuter());
		if (Outer > 0 || (Outer == 0 && !Object->IsA<UPackage>()))
		{
			Error = TEXT("Cannot resolve the import outer of ") + Object->GetPathName();
			return 0;
		}
		FPortableImport& Import = Package.Imports.AddDefaulted_GetRef();
		Import.ClassPackage = Object->GetClass()->GetOuter()->GetName();
		Import.ClassName = Object->GetClass()->GetName();
		Import.ObjectName = Object->GetName();
		Import.Outer = Outer;
		return Objects.Add(Object, -Package.Imports.Num());
	}

	// A dependency lookup must not add imports or exports after harvesting.
	int32 FindReference(UObject* Object) const
	{
		return Objects.FindRef(Object);
	}

	void AddSoftReference(FName PackageName)
	{
		if (!PackageName.IsNone() && PackageName != Root.GetFName())
		{
			SoftPackages.Add(PackageName);
		}
	}

	void Finalize()
	{
		for (const FName SoftPackage : SoftPackages)
		{
			Package.SoftReferences.Add(SoftPackage.ToString());
		}
		Package.SoftReferences.Sort([](const FString& A, const FString& B)
		                            { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
		for (const auto& Pair : Versions)
		{
			Package.CustomVersions.Add(FPortableVersion{Pair.Key, Pair.Value});
		}
		Package.CustomVersions.Sort([](const FPortableVersion& A, const FPortableVersion& B) { return A.Key < B.Key; });
	}

	UPackage& Root;
	FNiagaraTemplates NiagaraTemplates;
	FPortablePackage Package;
	TArray<UObject*> Queue;
	TMap<FGuid, int32> Versions;
	FString Error;
	int64 RemainingBytes = MaxSectionSize;

private:
	FGameRealm Filter;
	TMap<FNameEntryId, int32> Names;
	TMap<UObject*, int32> Objects;
	TSet<FName> SoftPackages;
};

/// One export's stream starts at zero, just like a package export serialized into its own buffer.
/// A resource marker may expand only during linking. Ordinary fixups are always width preserving.
class FPortableArchive final : public FArchiveUObject
{
public:
	FPortableArchive(FPackageSymbols& InSymbols, UObject& InOwner, FPortableExport& InExport,
	                 FArchiveSavePackageDataBuffer& SaveData)
	    : Symbols(InSymbols), Owner(InOwner), Export(InExport)
	{
		SetIsSaving(true);
		SetIsPersistent(true);
		SetFilterEditorOnly(true);
		SetPortFlags(PPF_DeepCompareInstances | PPF_DeepCompareDSOsOnly);
		SetSavePackageData(&SaveData);
	}

	bool ShouldSkipProperty(const FProperty* Property) const override
	{
		// An empty cue's saving serializer assigns zero to Duration.
		// UE's cooked export omits that field and inherits the runtime
		// default. Leave durations computed from real graph nodes alone.
		if (Property && Property->GetOwnerStruct() == USoundBase::StaticClass() &&
		    Property->GetFName() == GET_MEMBER_NAME_CHECKED(USoundBase, Duration) &&
		    Owner.GetClass() == USoundCue::StaticClass() && !CastChecked<USoundCue>(&Owner)->FirstNode)
		{
			return true;
		}
		// The layer and its parent link are game assets. Its builder and
		// settings can come from an uncooked-only module even though UE
		// declares the two properties on the runtime layer class.
		if (Property && Property->GetOwnerStruct() == UHLODLayer::StaticClass() && Owner.IsA<UHLODLayer>() &&
		    (Property->GetFName() == UHLODLayer::GetHLODBuilderSettingsPropertyName() ||
		     Property->GetFName() == TEXT("HLODBuilderClass")))
		{
			const auto* Field = CastField<FObjectProperty>(Property);
			const UObject* Value = Field ? Field->GetObjectPropertyValue_InContainer(&Owner) : nullptr;
			if (IsValid(Value))
			{
				const UClass* Type = Value->IsA<UClass>() ? CastChecked<UClass>(Value) : Value->GetClass();
				if (Type->GetPackage()->HasAnyPackageFlags(PKG_UncookedOnly | PKG_EditorOnly))
				{
					return true;
				}
			}
		}
		return FArchiveUObject::ShouldSkipProperty(Property);
	}

	FString GetArchiveName() const override
	{
		return Owner.GetPathName();
	}

	int64 Tell() override
	{
		return Position;
	}

	int64 TotalSize() override
	{
		return Export.Data.Num();
	}

	void Seek(int64 Offset) override
	{
		if (Offset < 0 || Offset > Export.Data.Num())
		{
			Fail(TEXT("Invalid seek during portable serialization"));
			return;
		}
		Position = static_cast<int32>(Offset);
	}

	void Serialize(void* Source, int64 Length) override
	{
		if (Length == 0 || IsError())
		{
			return;
		}
		if (Length < 0 || Length > MaxSectionSize - Position || !Source)
		{
			Fail(TEXT("Invalid portable write"));
			return;
		}
		const int32 End = Position + static_cast<int32>(Length);
		// Tagged property and script writers seek back to fill lengths. Never let an ordinary
		// backpatch overwrite a name, object or resource whose bytes belong to the linker.
		if (Position < Export.Data.Num() && OverlapsFixup(End))
		{
			Fail(TEXT("A property backpatch overlaps a relocation"));
			return;
		}
		if (End > Export.Data.Num())
		{
			const int32 Growth = End - Export.Data.Num();
			if (!ReserveBytes(Growth))
			{
				return;
			}
			Export.Data.AddUninitialized(Growth);
		}
		FMemory::Memcpy(Export.Data.GetData() + Position, Source, Length);
		Position = End;
	}

	using FArchiveUObject::operator<<;

	FArchive& operator<<(FName& Value) override
	{
		Emit(ERelocation::Name, Symbols.Name(Value), Value.GetNumber());
		return *this;
	}

	FArchive& operator<<(UObject*& Value) override
	{
		const int32 Index = Symbols.Reference(Value, !IsEditorOnlyPropertyOnTheStack());
		if (!Symbols.Error.IsEmpty())
		{
			Symbols.Error += TEXT(" while serializing ") + Owner.GetPathName();
			SetError();
			return *this;
		}
		if (Index)
		{
			Emit(ERelocation::Object, Index, 0);
		}
		else
		{
			int32 Null = 0;
			Serialize(&Null, sizeof(Null));
		}
		return *this;
	}

	FArchive& operator<<(FLazyObjectPtr& Value) override
	{
		// Persistent package loaders expect an ID, even for an unresolved lazy reference.
		FUniqueObjectGuid Id = Value.GetUniqueID();
		return *this << Id;
	}

	FArchive& operator<<(FSoftObjectPath& Value) override
	{
		FSoftObjectPath Copy(Value);
		const int32 Start = Position;
		Copy.SerializePath(*this);
		if (Position != Start)
		{
			Symbols.AddSoftReference(Copy.GetLongPackageFName());
		}
		return *this;
	}

	void PushSerializedProperty(FProperty* Property, bool bEditorOnly) override
	{
		FArchiveUObject::PushSerializedProperty(Property, bEditorOnly);
		const FStructProperty* Struct = CastField<FStructProperty>(Property);
		if (Struct && IsPlatformProperty(*Struct))
		{
			PlatformRanges.Add(FPlatformPropertyRange{Struct, Position, INDEX_NONE});
		}
	}

	void PopSerializedProperty(FProperty* Property, bool bEditorOnly) override
	{
		if (!PlatformRanges.IsEmpty() && PlatformRanges.Last().Property == Property &&
		    PlatformRanges.Last().End == INDEX_NONE)
		{
			PlatformRanges.Last().End = Position;
		}
		FArchiveUObject::PopSerializedProperty(Property, bEditorOnly);
	}

	bool FinalizeProperties()
	{
		return CompilePlatformProperties(Owner, PlatformRanges, Export, Symbols.Package, Symbols.RemainingBytes,
		                                 Symbols.Error);
	}

	void MarkScriptSerializationStart(const UObject* Object) override
	{
		if (Object == &Owner)
		{
			Export.ScriptStart = Position;
		}
	}

	void MarkScriptSerializationEnd(const UObject* Object) override
	{
		if (Object == &Owner)
		{
			Export.ScriptEnd = Position;
		}
	}

	bool SerializeBulkData(FBulkData&, const FBulkDataSerializationParams&) override
	{
		// Returning false would let FBulkData fall back to the author's local package format.
		Fail(TEXT("Bulk data requires a portable resource adapter"));
		return true;
	}

	bool AddResource(FResourceSlot&& Slot)
	{
		if (!ReserveBytes(Slot.Input.Num()))
		{
			return false;
		}
		Emit(ERelocation::Resource, Symbols.Package.Resources.Add(MoveTemp(Slot)), 0);
		return !IsError();
	}

private:
	static int32 Width(ERelocation Kind)
	{
		return Kind == ERelocation::Name ? 8 : Kind == ERelocation::Object ? 4 : 1;
	}

	bool OverlapsFixup(int32 End) const
	{
		const int32 Past = Algo::LowerBoundBy(Export.Relocations, End, &FRelocation::Offset);
		if (!Past)
		{
			return false;
		}
		const FRelocation& Last = Export.Relocations[Past - 1];
		return Last.Offset + Width(Last.Kind) > Position;
	}

	void Fail(const TCHAR* Description)
	{
		if (Symbols.Error.IsEmpty())
		{
			Symbols.Error = FString::Printf(TEXT("%s in %s"), Description, *Owner.GetPathName());
		}
		SetError();
	}

	bool ReserveBytes(int32 Count)
	{
		if (Count > Symbols.RemainingBytes)
		{
			Fail(TEXT("Portable package exceeds its size limit"));
			return false;
		}
		Symbols.RemainingBytes -= Count;
		return true;
	}

	void Emit(ERelocation Kind, int32 Index, int32 Number)
	{
		if (IsError())
		{
			return;
		}
		if (Position != Export.Data.Num())
		{
			Fail(TEXT("Cannot overwrite a symbol in a portable stream"));
			return;
		}
		const int32 Count = Width(Kind);
		if (ReserveBytes(Count))
		{
			Export.Relocations.Add(FRelocation{Position, Kind, Index, Number});
			Export.Data.AddZeroed(Count);
			Position += Count;
		}
	}

	FPackageSymbols& Symbols;
	UObject& Owner;
	FPortableExport& Export;
	TArray<FPlatformPropertyRange> PlatformRanges;
	int32 Position = 0;
};

// Only carry tags that describe runtime identity, type relationships or searchable game
// properties. In particular, import metadata and editor extension callbacks can expose filenames.
bool IsRuntimeTag(const UObject& Object, const UObject::FAssetRegistryTag& Tag)
{
	static const TSet<FName> StandardTags{
	    TEXT("PrimaryAssetType"),  TEXT("PrimaryAssetName"),      TEXT("ParentClass"),    TEXT("ParentClassPath"),
	    TEXT("NativeParentClass"), TEXT("NativeParentClassPath"), TEXT("GeneratedClass"), TEXT("GeneratedClassPath"),
	    TEXT("ClassFlags"),        TEXT("RowStructure"),          TEXT("Skeleton")};
	if (Tag.Name.IsNone() || Tag.Name == UObject::SourceFileTagName() || Tag.Value.IsEmpty() ||
	    Tag.Value.Contains(TEXT(":\\")) || Tag.Value.Contains(TEXT(":/")) || Tag.Value.Contains(TEXT("\\\\")) ||
	    Tag.Value.Contains(TEXT("/Users/")) || Tag.Value.Contains(TEXT("/home/")) ||
	    Tag.Value.Contains(TEXT("/Volumes/")) || Tag.Value.Contains(TEXT("/tmp/")))
	{
		return false;
	}
	if (StandardTags.Contains(Tag.Name))
	{
		return true;
	}
	const FProperty* Property = FindFProperty<FProperty>(Object.GetClass(), Tag.Name);
	return Property && Property->HasAnyPropertyFlags(CPF_AssetRegistrySearchable) &&
	       !Property->HasAnyPropertyFlags(CPF_Transient) && !Property->IsEditorOnlyProperty();
}

// Keep bundle boundaries explicit. The runtime never has to apply reflected ImportText to a
// tag provided by an untrusted archive. Lines separate bundles and tabs separate asset paths.
bool AppendBundleTags(FPackageSymbols& Symbols, const FAssetBundleData& Bundles, FPortableExport& Export)
{
	FString Encoded;
	TSet<FName> Names;
	for (const FAssetBundleEntry& Bundle : Bundles.Bundles)
	{
		const FString Name = Bundle.BundleName.ToString();
		if (!Bundle.IsValid() || Names.Contains(Bundle.BundleName) || Name.Contains(TEXT("\n")) ||
		    Name.Contains(TEXT("\r")) || Name.Contains(TEXT("\t")))
		{
			return false;
		}
		if (!Encoded.IsEmpty())
		{
			Encoded += TEXT("\n");
		}
		Names.Add(Bundle.BundleName);
		Encoded += Name;
		TSet<FTopLevelAssetPath> Seen;
		for (const FTopLevelAssetPath& Asset : Bundle.AssetPaths)
		{
			const FString Path = Asset.ToString();
			if (Asset.GetAssetName().IsNone() || !FPackageName::IsValidObjectPath(Path) || Seen.Contains(Asset))
			{
				return false;
			}
			Seen.Add(Asset);
			Symbols.AddSoftReference(Asset.GetPackageName());
			Encoded += TEXT("\t");
			Encoded += Path;
		}
	}
	if (!Encoded.IsEmpty())
	{
		Export.AssetTags.Add(FPortableAssetTag{TEXT("AssetBundleData"), MoveTemp(Encoded)});
	}
	return true;
}

bool CollectRuntimeTags(FPackageSymbols& Symbols, UObject& Object, const ITargetPlatform* Platform,
                        FPortableExport& Export)
{
	FAssetRegistryTagsContextData Context(&Object, EAssetRegistryTagsCaller::SavePackage);
	Context.TargetPlatform = Platform;
	Context.bProceduralSave = true;
	Context.bWantsBundleResult = true;
	Object.GetAssetRegistryTags(Context);
	for (auto& Pair : Context.Tags)
	{
		if (Pair.Key != TEXT("AssetBundleData") && IsRuntimeTag(Object, Pair.Value))
		{
			Export.AssetTags.Add(FPortableAssetTag{Pair.Key.ToString(), MoveTemp(Pair.Value.Value)});
		}
	}
	if (Context.BundleResult && !AppendBundleTags(Symbols, *Context.BundleResult, Export))
	{
		Symbols.Error = TEXT("Invalid asset bundle in ") + Object.GetPathName();
		return false;
	}
	Export.AssetTags.Sort([](const FPortableAssetTag& A, const FPortableAssetTag& B)
	                      { return A.Name.Compare(B.Name, ESearchCase::CaseSensitive) < 0; });
	return true;
}

// Preloads participate in harvesting. Template ordering is computed only
// after all serialized fields and preloads have contributed their symbols.
void HarvestDependencies(FPackageSymbols& Symbols, UObject& Object, FPortableExport& Export)
{
	if (UClass* Class = Cast<UClass>(&Object))
	{
		Symbols.Reference(Class->GetDefaultObject(false));
	}

	TArray<UObject*> Preloads;
	Object.GetPreloadDependencies(Preloads);
	for (UObject* Preload : Preloads)
	{
		if (IsValid(Preload) && Preload->GetPackage() != UObject::StaticClass()->GetPackage())
		{
			if (const int32 Dependency = Symbols.Reference(Preload))
			{
				Export.Dependencies[0].Add(Dependency);
			}
		}
	}
	if (Object.HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		Export.Dependencies[0].Add(Export.Outer);
	}
}

// Match the native linker's inclusion rule. Enumerating all archetype
// children here must never pull an unreferenced editor template into the
// game. A class depends on the archetypes of its retained CDO children.
void AddTemplateDependencies(const FPackageSymbols& Symbols, UObject& Template, bool bUseArchetype,
                             TArray<int32>& Dependencies)
{
	TArray<UObject*> Children;
	GetObjectsWithOuter(&Template, Children);
	for (UObject* Child : Children)
	{
		if (!Child->HasAnyFlags(RF_DefaultSubObject | RF_ArchetypeObject) || !Symbols.FindReference(Child))
		{
			continue;
		}
		UObject* Dependency = bUseArchetype ? Child->GetArchetype() : Child;
		if (const int32 Reference = Symbols.FindReference(Dependency))
		{
			Dependencies.Add(Reference);
		}
	}
}

void FinalizeDependencies(const FPackageSymbols& Symbols, UObject& Object, int32 Index, FPortableExport& Export)
{
	UClass* Class = Cast<UClass>(&Object);
	UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
	const int32 DefaultIndex = Symbols.FindReference(Default);
	AddTemplateDependencies(Symbols, *Object.GetArchetype(), false, Export.Dependencies[2]);
	if (Default)
	{
		AddTemplateDependencies(Symbols, *Default, true, Export.Dependencies[0]);
	}

	// A class must be serialized before its own default object can be created.
	for (TArray<int32>& Group : Export.Dependencies)
	{
		Group.RemoveAll([Index, DefaultIndex](int32 Dependency)
		                { return !Dependency || Dependency == Index || Dependency == DefaultIndex; });
		Group.Sort();
		Group.SetNum(Algo::Unique(Group), EAllowShrinking::No);
	}
}

bool CaptureExport(FPackageSymbols& Symbols, int32 Index, FArchiveSavePackageDataBuffer& SaveData)
{
	UObject& Object = *Symbols.Queue[Index - 1];
	FAnimationCodecScope AnimationCodecs(Object);
	if (!AnimationCodecs.PrepareTiming(Symbols.Error))
	{
		return false;
	}
	FPortableExport Export;
	Export.ObjectName = Object.GetName();
	Export.ObjectFlags = Object.GetMaskedFlags(RF_Load);
	Export.Class = Symbols.Reference(Object.GetClass());
	Export.Outer = Symbols.Reference(Object.GetOuter());
	Export.Template = Symbols.Reference(Object.GetArchetype());
	const UStruct* Struct = Cast<UStruct>(&Object);
	UStruct* Super = Struct ? Struct->GetSuperStruct() : nullptr;
	Export.Super = Symbols.Reference(Super);
	if (!Export.Class || !Export.Template || (Object.GetOuter() != &Symbols.Root && !Export.Outer) ||
	    (Super && !Export.Super))
	{
		Symbols.Error = TEXT("Incomplete runtime type, archetype or outer in ") + Object.GetPathName();
		return false;
	}

	FPortableArchive Archive(Symbols, Object, Export, SaveData);
	if (Object.HasAnyFlags(RF_ClassDefaultObject))
	{
		Object.GetClass()->SerializeDefaultObject(&Object, Archive);
	}
	else
	{
		bool bHandled = false;
		if (!TrySerializePortableResource(
		        Object, Archive, [&Archive](FResourceSlot&& Slot) { return Archive.AddResource(MoveTemp(Slot)); },
		        bHandled, Symbols.Error))
		{
			return false;
		}
		if (!bHandled)
		{
			// The native script serializer uses the same virtual name and object operators for
			// function operands and field paths. Copying the in-memory bytecode would leak pointers.
			Object.Serialize(Archive);
			FResourceSlot Shader;
			bool bRequiresProgram = false;
			if (Archive.IsError() ||
			    !CompileNiagaraProgram(Symbols.NiagaraTemplates, Object, Shader, bRequiresProgram, Symbols.Error))
			{
				if (Symbols.Error.IsEmpty())
				{
					Symbols.Error = TEXT("Cannot serialize the runtime export ") + Object.GetPathName();
				}
				return false;
			}
			if (bRequiresProgram)
			{
				// The script's public serializer prepares literals, bindings and
				// bytecode. Replace only its empty native shader array. Local
				// editor shader data must never become an input to the linker.
				const int32 End = Export.Data.Num();
				const int32 CountOffset = End - int32(sizeof(int32));
				const int32 GuidBytes = CountOffset - Export.ScriptEnd;
				if (Archive.Tell() != End || Export.ScriptEnd < 0 || (GuidBytes != 4 && GuidBytes != 20) ||
				    FPlatformMemory::ReadUnaligned<uint32>(Export.Data.GetData() + Export.ScriptEnd) !=
				        (GuidBytes == 4 ? 0u : 1u) ||
				    !FMemory::MemIsZero(Export.Data.GetData() + CountOffset, sizeof(int32)) ||
				    (!Export.Relocations.IsEmpty() && Export.Relocations.Last().Offset >= Export.ScriptEnd))
				{
					Symbols.Error = TEXT("Unexpected native Niagara shader data in ") + Object.GetPathName();
					return false;
				}
				Archive.Seek(CountOffset);
				Export.Data.SetNum(CountOffset, EAllowShrinking::No);
				Symbols.RemainingBytes += sizeof(int32);
				if (!Archive.AddResource(MoveTemp(Shader)))
				{
					return false;
				}
			}
		}
	}

	if (!Symbols.Error.IsEmpty() || Archive.IsError() || Archive.Tell() != Export.Data.Num())
	{
		if (Symbols.Error.IsEmpty())
		{
			Symbols.Error = TEXT("Could not complete the portable stream for ") + Object.GetPathName();
		}
		return false;
	}
	if (!Archive.FinalizeProperties())
	{
		return false;
	}
	for (const FCustomVersion& Version : Archive.GetCustomVersions().GetAllVersions())
	{
		const int32* Existing = Symbols.Versions.Find(Version.Key);
		if (Existing && *Existing != Version.Version)
		{
			Symbols.Error = TEXT("Inconsistent custom serialization versions in ") + Object.GetPathName();
			return false;
		}
		Symbols.Versions.Add(Version.Key, Version.Version);
	}
	if (Archive.ContainsCode())
	{
		Symbols.Package.PackageFlags |= PKG_ContainsScript;
	}
	if (Archive.ContainsMap())
	{
		Symbols.Package.PackageFlags |= PKG_ContainsMap;
	}
	Export.bIsAsset = Object.IsAsset();
	if (Export.bIsAsset && !CollectRuntimeTags(Symbols, Object, Archive.CookingTarget(), Export))
	{
		return false;
	}
	HarvestDependencies(Symbols, Object, Export);
	Symbols.Package.Exports.Add(MoveTemp(Export));
	return Symbols.Error.IsEmpty();
}
} // namespace

bool CompilePackage(UPackage& Package, ModContent::FPortablePackage& Out, FString& Error)
{
	if (!IsInGameThread() || !Package.IsFullyLoaded() || Package.HasAnyPackageFlags(PKG_Cooked) ||
	    !Package.GetName().StartsWith(TEXT("/Mod_"), ESearchCase::CaseSensitive))
	{
		Error = TEXT("Portable compilation requires a fully loaded, migrated source package on the game thread.");
		return false;
	}

	// UE's tagged class and field serializers use a save context to select their runtime schema.
	// This is the local editor's game descriptor, never a request to cook data for this machine.
	FObjectSaveContextData SaveContext;
	SaveContext.TargetPlatform =
	    GetTargetPlatformManagerRef().FindTargetPlatform(FPlatformProperties::IniPlatformName());
	if (!SaveContext.TargetPlatform || SaveContext.TargetPlatform->HasEditorOnlyData())
	{
		Error = TEXT("The installed editor could not provide its game serialization context.");
		return false;
	}
	SaveContext.OriginalPackageFlags = Package.GetPackageFlags();
	SaveContext.CookingDLC = UE::Cook::ECookingDLC::Yes;
	SaveContext.ObjectSaveContextPhase = EObjectSaveContextPhase::Write;
	SaveContext.bProceduralSave = true;
	// Pre-save may change object flags, dependencies or the set of
	// subobjects. Build the inclusion cache only after these callbacks.
	if (!PrepareNiagaraPackage(Package, SaveContext, Error) || !PrepareRigVMDefaults(Package, SaveContext, Error) ||
	    !PrepareMovieSceneSequences(Package, SaveContext, Error))
	{
		return false;
	}
	FArchiveSavePackageDataBuffer SaveData(SaveContext, &Package);

	FPackageSymbols Symbols(Package);
	Symbols.QueueRoots();
	if (!Symbols.Error.IsEmpty())
	{
		Error = MoveTemp(Symbols.Error);
		return false;
	}
	if (Symbols.Queue.IsEmpty())
	{
		Error = TEXT("No runtime exports in ") + Package.GetName();
		return false;
	}
	// CaptureExport appends reachable objects. Never cache a reference into the queue across a call.
	for (int32 Index = 0; Index < Symbols.Queue.Num(); ++Index)
	{
		SaveContext.Object = Symbols.Queue[Index];
		if (!CaptureExport(Symbols, Index + 1, SaveData))
		{
			Error = Symbols.Error.IsEmpty() ? TEXT("Could not serialize ") + SaveContext.Object->GetPathName()
			                                : MoveTemp(Symbols.Error);
			return false;
		}
	}
	for (int32 Index = 0; Index < Symbols.Queue.Num(); ++Index)
	{
		FinalizeDependencies(Symbols, *Symbols.Queue[Index], Index + 1, Symbols.Package.Exports[Index]);
	}
	Symbols.Finalize();
	Out = MoveTemp(Symbols.Package);
	return true;
}
} // namespace Mod::Editor
