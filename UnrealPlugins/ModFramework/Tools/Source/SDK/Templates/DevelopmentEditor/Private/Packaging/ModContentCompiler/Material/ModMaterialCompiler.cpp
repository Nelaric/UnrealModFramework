// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialCompiler.cpp
 * @brief Preserves native parameter caches and defers shader map linking.
 */
#include "ModMaterialCompiler.h"

#include "ModMaterialTemplate.h"

#include "Material/ModSurfaceProgram.h"
#include "MaterialCachedData.h"
#include "Serialization/ArchiveProxy.h"
#include "UObject/UnrealType.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/ScopeExit.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/RenderingObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"

namespace Mod::Editor
{
namespace MaterialCompilation
{
// Parent lookups in the engine can recurse or resolve to a fallback material.
// Validate the actual hard references before calling any of those lookups.
bool ValidateMaterialParent(const UMaterialInstanceConstant& Instance, FString& Error)
{
	TSet<const UMaterialInterface*> Visited;
	const UMaterialInterface* Current = &Instance;
	while (IsValid(Current) && !Current->HasAnyFlags(RF_Transient | RF_NeedLoad | RF_NeedPostLoad) &&
	       !Current->IsEditorOnly())
	{
		if (Visited.Contains(Current))
		{
			Error = TEXT("Cyclic material parent chain at ") + Current->GetPathName();
			return false;
		}
		Visited.Add(Current);
		if (Current->IsA<UMaterial>())
		{
			return true;
		}

		const auto* ParentInstance = Cast<UMaterialInstanceConstant>(Current);
		if (!ParentInstance)
		{
			break;
		}
		Current = ParentInstance->Parent;
	}
	Error = TEXT("Missing or non-persistent material parent for ") + Instance.GetPathName();
	return false;
}

bool PrepareInstance(UMaterialInstanceConstant& Instance, FString& Error)
{
	if (!ValidateMaterialParent(Instance, Error))
	{
		return false;
	}
	if (!Instance.bHasStaticPermutationResource &&
	    (Instance.HasStaticParameters() || Instance.HasOverridenBaseProperties()))
	{
		Error = TEXT("Missing static permutation state for ") + Instance.GetPathName();
		return false;
	}
	// Cooked instances always require the cache, even with no local shader.
	if (&Instance.GetCachedInstanceData() == &FMaterialInstanceCachedData::EmptyData)
	{
		Instance.UpdateCachedData();
		if (&Instance.GetCachedInstanceData() == &FMaterialInstanceCachedData::EmptyData)
		{
			Error = TEXT("Could not build the material instance parameter cache for ") + Instance.GetPathName();
			return false;
		}
	}
	return true;
}

bool SerializeInstanceCache(UMaterialInstanceConstant& Instance, FArchive& Properties, FString& Error)
{
	// The public reflected struct describes the cache even in distributions
	// that do not export its generated StaticStruct function.
	auto* CacheType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.MaterialInstanceCachedData"));
	if (!CacheType || CacheType->GetStructureSize() != sizeof(FMaterialInstanceCachedData))
	{
		Error = TEXT("The host SDK lacks the material instance parameter cache schema.");
		return false;
	}
	bool bHasCache = true;
	Properties << bHasCache;
	FMaterialInstanceCachedData Cache = Instance.GetCachedInstanceData();
	CacheType->SerializeTaggedProperties(Properties, reinterpret_cast<uint8*>(&Cache), CacheType, nullptr);
	return !Properties.IsError();
}

// Only expanded surfaces no longer need compilation dependencies. Forward
// every runtime binding to the package archive without editing the source cache.
class FInlinedMaterialArchive final : public FArchiveProxy
{
public:
	using FArchiveProxy::FArchiveProxy;

	bool ShouldSkipProperty(const FProperty* Property) const override
	{
		if (Property &&
		    (Property->GetFName() == TEXT("FunctionInfos") || Property->GetFName() == TEXT("FunctionInfosStateCRC")) &&
		    Property->GetOwnerStruct() &&
		    Property->GetOwnerStruct()->GetFName() == TEXT("MaterialCachedExpressionData"))
		{
			return true;
		}
		return FArchiveProxy::ShouldSkipProperty(Property);
	}
};

// Emit UE 5.6's material cache with the exact live texture table selected
// by the compiler. All parameter defaults keep their own original order.
bool SerializeBoundTextures(UMaterialInterface& Material, FArchive& Properties, const FSurfaceLayout& Layout,
                            FString& Error)
{
	auto* CacheType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.MaterialCachedExpressionData"));
	if (!CacheType || CacheType->GetStructureSize() != sizeof(FMaterialCachedExpressionData))
	{
		Error = TEXT("Missing material expression cache schema for ") + Material.GetPathName();
		return false;
	}

	FMaterialCachedExpressionData Bound = Material.GetCachedExpressionData();
	const auto References = Material.GetReferencedTextures();
	Bound.ReferencedTextures.Reset(Layout.Count);
	for (int32 I = 0; I < Layout.Count; ++I)
	{
		Bound.ReferencedTextures.Add(References[Layout.Source[I]]);
	}
	Material.bIncludedInBaseGame = Properties.GetCookContext()->GetCookingDLC() == UE::Cook::ECookingDLC::No;
	Material.UObject::Serialize(Properties);
	bool bHasCache = true;
	Properties << bHasCache;
	FInlinedMaterialArchive Inlined(Properties);
	CacheType->SerializeTaggedProperties(Inlined, reinterpret_cast<uint8*>(&Bound), CacheType, nullptr);
	return !Inlined.IsError();
}

bool SerializeRuntimeMaterial(UMaterialInterface& Material, UMaterialInstanceConstant* Instance, FArchive& Properties,
                              TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error)
{
	const bool bNeedsProgram = !Instance || Instance->bHasStaticPermutationResource;
	FCompiledMaterial Compiled;
	if (bNeedsProgram && !ResolveMaterialTemplate(Material, Compiled, Error))
	{
		return false;
	}

	// UE 5.6 emits the reflected fields and cached expression data before
	// the instance cache and the native shader stream. Calling the derived
	// serializer would also reset texture overrides and invoke editor
	// shader-library logic, even on a parameter-only instance.
	Properties.UsingCustomVersion(FRenderingObjectVersion::GUID);
	Properties.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Properties.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	Properties.UsingCustomVersion(FUE5ReleaseStreamObjectVersion::GUID);
	// Both base materials and static instances own an inline shader
	// stream. Its version context is also needed by the instance cache.
	Properties.UsingCustomVersion(FEditorObjectVersion::GUID);
	Properties.UsingCustomVersion(FReleaseObjectVersion::GUID);
	const bool bSurface = !Instance && ModContent::SurfaceIR::IsLibraryVersion(Compiled.Slot.Version);
	if (bSurface && Compiled.Layout.Count > 0)
	{
		if (!SerializeBoundTextures(Material, Properties, Compiled.Layout, Error))
		{
			return false;
		}
	}
	else if (bSurface && !Material.GetCachedExpressionData().FunctionInfos.IsEmpty())
	{
		FInlinedMaterialArchive Inlined(Properties);
		Material.UMaterialInterface::Serialize(Inlined);
		if (Inlined.IsError())
		{
			return false;
		}
	}
	else
	{
		Material.UMaterialInterface::Serialize(Properties);
	}
	if (Properties.IsError() || (Instance && !SerializeInstanceCache(*Instance, Properties, Error)))
	{
		return false;
	}
	// Parameter-only instances inherit the parent program and end at
	// the cache. Even an empty local shader array would shift the stream.
	return !bNeedsProgram || AddResource(MoveTemp(Compiled.Slot));
}
} // namespace MaterialCompilation

bool CompileMaterial(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                     FString& Error)
{
	using namespace MaterialCompilation;
	UMaterial* Base = Object.GetClass() == UMaterial::StaticClass() ? static_cast<UMaterial*>(&Object) : nullptr;
	UMaterialInstanceConstant* Instance = Object.GetClass() == UMaterialInstanceConstant::StaticClass()
	                                          ? static_cast<UMaterialInstanceConstant*>(&Object)
	                                          : nullptr;
	if (!Base && !Instance)
	{
		Error = TEXT("Unsupported material interface ") + Object.GetClass()->GetPathName() + TEXT(" on ") +
		        Object.GetPathName();
		return false;
	}
	if (!Properties.IsCooking() || !Properties.GetCookContext() || !Properties.IsFilterEditorOnly())
	{
		Error = TEXT("Material export requires the runtime serialization context for ") + Object.GetPathName();
		return false;
	}
	if (Instance && !PrepareInstance(*Instance, Error))
	{
		return false;
	}
	if (Base && &Base->GetCachedExpressionData() == &FMaterialCachedExpressionData::EmptyData)
	{
		Error = TEXT("Missing shader expression cache on ") + Object.GetPathName();
		return false;
	}
	const auto& Nanite = Base ? Base->NaniteOverrideMaterial : Instance->NaniteOverrideMaterial;
	if (Nanite.GetOverrideMaterial())
	{
		// Native serialization can discard this reference on the author's RHI.
		Error = TEXT("Material has a platform-dependent Nanite override: ") + Object.GetPathName();
		return false;
	}

	auto& Material = static_cast<UMaterialInterface&>(Object);
	const bool bWasIncludedInBaseGame = Material.bIncludedInBaseGame;
	ON_SCOPE_EXIT
	{
		Material.bIncludedInBaseGame = bWasIncludedInBaseGame;
	};
	if (!SerializeRuntimeMaterial(Material, Instance, Properties, AddResource, Error))
	{
		if (Error.IsEmpty())
		{
			Error = TEXT("Could not encode the runtime material for ") + Object.GetPathName();
		}
		return false;
	}
	if (Properties.IsError() && Error.IsEmpty())
	{
		Error = TEXT("Could not serialize material ") + Object.GetPathName();
	}
	return !Properties.IsError();
}
} // namespace Mod::Editor
