// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialProgram.h
 * @brief Symbolic imports of material programs compiled by the host.
 * @details Host and author derive the same canonical bytes. Untrusted
 * input selects an exact record. It never supplies a frozen shader,
 * native code, a type pointer or an arbitrary path to load.
 */
#pragma once

#include "ModPortableContent.h"

#include "Engine/TextureCollection.h"
#include "MaterialTypes.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Serialization/MemoryWriter.h"
#include "StaticParameterSet.h"

/// Binding protocol shared by the author editor and the rendering host.
namespace ModContent::MaterialIR
{
/// Maximum bytes describing one shader program and its bindings.
inline constexpr int32 MaxProgramSize = 1024 * 1024;

/// Slot revision for exact template imports.
inline constexpr uint32 ProgramVersion = 2;

/** @brief Selects loaded engine and plugin assets eligible for sharing.
 * @param Material Candidate on the game thread.
 * @return Whether this object owns a persistent material program in a
 * namespace shared by the SDK and game. Neither project's private
 * /Game tree nor other Mods are sources for shader programs.
 */
inline bool IsTemplate(const UMaterialInterface& Material)
{
	if (Material.HasAnyFlags(RF_Transient | RF_ClassDefaultObject | RF_NeedLoad | RF_NeedPostLoad | RF_BeginDestroyed |
	                         RF_FinishDestroyed) ||
	    !Material.HasAnyFlags(RF_Public) || !Material.IsAsset())
	{
		return false;
	}
	const FString Path = Material.GetPathName();
	if (Path.StartsWith(TEXT("/Game/")) || Path.StartsWith(TEXT("/Mod_")) || Path.StartsWith(TEXT("/Temp/")) ||
	    Path.StartsWith(TEXT("/Engine/Editor")) || Path.StartsWith(TEXT("/Engine/Transient")))
	{
		return false;
	}
	if (Material.GetClass() == UMaterial::StaticClass())
	{
		return true;
	}
	const auto* Instance = Cast<UMaterialInstanceConstant>(&Material);
	return Instance && Instance->GetClass() == UMaterialInstanceConstant::StaticClass() && Instance->Parent &&
	       Instance->bHasStaticPermutationResource;
}

/** @brief Emits runtime parameter symbols in a canonical order.
 * @param Owner Material supplying the parameter lookup schema.
 * @param Archive Owning program stream in save mode.
 * @return False when the layout cannot be represented within the budget.
 */
inline bool WriteBindings(const UMaterialInterface& Owner, FArchive& Archive)
{
	TArray<FMaterialParameterInfo> Parameters;
	TArray<FGuid> EditorIds;
	for (uint8 Kind = 0; Kind < uint8(EMaterialParameterType::NumRuntime); ++Kind)
	{
		Owner.GetAllParameterInfoOfType(EMaterialParameterType(Kind), Parameters, EditorIds);
		int32 Count = Parameters.Num();
		if (Count > 16384)
		{
			return false;
		}
		Parameters.Sort(
		    [](const FMaterialParameterInfo& Left, const FMaterialParameterInfo& Right)
		    {
			    if (Left.Association != Right.Association)
			    {
				    return Left.Association.GetValue() < Right.Association.GetValue();
			    }
			    if (Left.Index != Right.Index)
			    {
				    return Left.Index < Right.Index;
			    }
			    return Left.Name.LexicalLess(Right.Name);
		    });
		Archive << Kind << Count;
		for (auto& Parameter : Parameters)
		{
			FString Name = Parameter.Name.ToString().ToLower();
			uint8 Association = uint8(Parameter.Association.GetValue());
			Archive << Name << Association << Parameter.Index;
			if (Archive.Tell() > MaxProgramSize)
			{
				return false;
			}
		}
	}
	return !Archive.IsError();
}

/** @brief Encodes a positional list consumed by material expressions.
 * @tparam ObjectType Engine object type referenced by this list.
 * @param Objects Ordered references including null placeholders.
 * @param Archive Output with a bounded program size.
 * @return False if the list exceeds the program budget.
 * @details A cooked FName can reuse another object's display case.
 * All template path comparisons use the same name folding on both sides.
 */
template <typename ObjectType> bool WriteObjects(TConstArrayView<TObjectPtr<ObjectType>> Objects, FArchive& Archive)
{
	int32 Count = Objects.Num();
	Archive << Count;
	for (const auto& Object : Objects)
	{
		FString Path = Object ? Object->GetPathName().ToLower() : FString();
		Archive << Path;
		if (Archive.Tell() > MaxProgramSize)
		{
			return false;
		}
	}
	return !Archive.IsError();
}

/** @brief Binds a static instance to its inherited runtime switches.
 * @param Owner Instance or base material selecting the program.
 * @param Archive Accumulated template identity.
 * @return False for a cycle or an oversized parameter chain.
 * @details The base state ID alone cannot identify a static permutation.
 * Include switch values, expression identities and ordered layer inputs
 * from each parent instance. Uniform overrides remain instance data.
 */
inline bool WritePermutation(const UMaterialInterface& Owner, FArchive& Archive)
{
	const UMaterialInterface* Current = &Owner;
	for (int32 Depth = 0; const auto* Instance = Cast<UMaterialInstanceConstant>(Current); ++Depth)
	{
		if (Depth >= 128 || !IsValid(Instance->Parent))
		{
			return false;
		}
		Current = Instance->Parent;
		FString ParentPath = Current->GetPathName().ToLower();
		auto Parameters = Instance->GetStaticParameters();
		int32 Count = Parameters.StaticSwitchParameters.Num();
		Archive << ParentPath << Count;
		for (auto& Switch : Parameters.StaticSwitchParameters)
		{
			FString Name = Switch.ParameterInfo.Name.ToString().ToLower();
			uint8 Association = uint8(Switch.ParameterInfo.Association.GetValue());
			Archive << Name << Association << Switch.ParameterInfo.Index << Switch.ExpressionGUID;
			Archive << Switch.bOverride << Switch.Value;
			if (Archive.Tell() > MaxProgramSize)
			{
				return false;
			}
		}
		uint8 HasLayers = Parameters.bHasMaterialLayers;
		Archive << HasLayers;
		if (!WriteObjects<UMaterialFunctionInterface>(Parameters.MaterialLayers.Layers, Archive) ||
		    !WriteObjects<UMaterialFunctionInterface>(Parameters.MaterialLayers.Blends, Archive))
		{
			return false;
		}
	}
	return !Archive.IsError() && Current && Current->GetClass() == UMaterial::StaticClass();
}

/** @brief Writes the portion shared by an asset and its template.
 * @param Owner Material supplying the graph's uniform layout.
 * @param Archive Accumulated template identity.
 * @return False when an input cannot be represented within the budget.
 * @details Texture indices are consumed by compiled uniform expressions.
 * Their original sequence must remain intact.
 */
inline bool WriteProgramInputs(const UMaterialInterface& Owner, FArchive& Archive)
{
	return WriteBindings(Owner, Archive) && WriteObjects<UObject>(Owner.GetReferencedTextures(), Archive) &&
	       WriteObjects<UTextureCollection>(Owner.GetReferencedTextureCollections(), Archive) &&
	       WritePermutation(Owner, Archive) && Archive.Tell() <= MaxProgramSize;
}

/** @brief Creates a symbolic program import with its uniform layout.
 * @param Owner Shared host template, never the renamed Mod export.
 * @param Out Receives bytes to compare directly with target records.
 * @pre Called on the game thread with a validated template.
 * @return False for a missing host revision or excessive binding data.
 * @failure Discard partial bytes. Never match on the path alone.
 */
inline bool EncodeProgram(const UMaterialInterface& Owner, TArray<uint8>& Out)
{
	const UMaterial* Base = Owner.GetMaterial();
	if (!IsValid(Base) || !Base->StateId.IsValid())
	{
		return false;
	}
	FMemoryWriter Writer(Out, true);
	FString OwnerPath = Owner.GetPathName().ToLower();
	FString BasePath = Base->GetPathName().ToLower();
	FGuid Revision = Base->StateId;
	uint8 Domain = uint8(Base->MaterialDomain.GetValue());
	uint8 Blend = uint8(Owner.GetBlendMode());
	uint16 Shading = Owner.GetShadingModels().GetShadingModelField();
	uint8 TwoSided = Owner.IsTwoSided() ? 1 : 0;
	uint8 StaticInstance = Owner.IsA<UMaterialInstanceConstant>() ? 1 : 0;
	// The export validator checks the discriminator before allowing
	// either native layout. Only base materials carry the Nanite flag.
	Writer << StaticInstance << OwnerPath << BasePath << Revision << Domain << Blend << Shading << TwoSided;
	return WriteProgramInputs(Owner, Writer);
}
} // namespace ModContent::MaterialIR
