// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshCompiler.cpp
 * @brief Collects imported geometry and semantic deformation inputs.
 */
#include "ModSkeletalMeshCompiler.h"

#include "Animation/MorphTarget.h"
#include "Animation/SkinWeightProfile.h"
#include "AssetCompilingManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshLODSettings.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/BodySetup.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "../StaticMesh/ModStaticMeshNanite.h"
#include "Serialization/MemoryWriter.h"
#include "SkeletalMesh/ModSkeletalMeshFormat.h"
#include "UObject/AnimObjectVersion.h"
#include "UObject/CoreObjectVersion.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/NiagaraObjectVersion.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/RenderingObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"
#include "UObject/UE5SpecialProjectStreamObjectVersion.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
namespace
{
namespace SkinIR = ModContent::SkeletalMeshIR;

/// Bounds every write, including nested math serializers.
class FSkinSourceWriter final : public FMemoryWriter
{
public:
	explicit FSkinSourceWriter(TArray<uint8>& Storage) : FMemoryWriter(Storage, true)
	{
	}

	void Serialize(void* Source, int64 Length) override
	{
		if (IsError() || Length < 0 || Length > SkinIR::MaxBytes - Tell())
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Source, Length);
	}

	template <typename T> void Value(T Item)
	{
		*this << Item;
	}

	void Name(FName Key)
	{
		const FString Text = Key.ToString();
		const FTCHARToUTF8 Encoded(*Text);
		Value(Encoded.Length());
		Serialize(const_cast<ANSICHAR*>(Encoded.Get()), Encoded.Length());
	}

	template <typename T> void Sequence(const TArray<T>& Items)
	{
		Value(Items.Num());
		for (const T& Item : Items)
		{
			Value(Item);
		}
	}
};

// Cooked desktop archives may discard the CPU deltas. Retain them for mobile in the same source program.
bool WriteMorph(UMorphTarget& Morph, FArchive& Ar, FString& Error)
{
	if (!Morph.UsesBuiltinMorphTargetCompression() || Morph.GetMorphLODModels().Num() > SkinIR::MaxLods)
	{
		Error = TEXT("Unsupported skeletal morph compression or LOD count in ") + Morph.GetPathName();
		return false;
	}
	Morph.UObject::Serialize(Ar);
	Ar.UsingCustomVersion(FEditorObjectVersion::GUID);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5SpecialProjectStreamObjectVersion::GUID);
	const FStripDataFlags Strip(Ar);
	int32 Count = Morph.GetMorphLODModels().Num();
	Ar << Count;
	for (FMorphTargetLODModel& Model : Morph.GetMorphLODModels())
	{
		bool bStripped = false;
		FString NoSourcePath;
		Ar << bStripped << Model.Vertices << Model.NumBaseMeshVerts << Model.SectionIndices << Model.bGeneratedByEngine;
		Ar << NoSourcePath;
	}
	return !Ar.IsError();
}

void DeclareSkinVersions(FArchive& Ar)
{
	// These two serialized GUIDs are public protocol identities. The installed Engine DLL does not
	// export the static storage of the legacy version objects.
	Ar.UsingCustomVersion(FGuid(0xd78a4a00, 0xe8584697, 0xbaa819b5, 0x487d46b4));
	Ar.UsingCustomVersion(FGuid(0x5579f886, 0x933a4c1f, 0x83ba087b, 0x6361b92f));
	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);
	Ar.UsingCustomVersion(FEditorObjectVersion::GUID);
	Ar.UsingCustomVersion(FCoreObjectVersion::GUID);
	Ar.UsingCustomVersion(FRenderingObjectVersion::GUID);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Ar.UsingCustomVersion(FNiagaraObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5ReleaseStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5SpecialProjectStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FAnimObjectVersion::GUID);
	Ar.UsingCustomVersion(FReleaseObjectVersion::GUID);
}

void WriteSkeletalProperties(USkeletalMesh& Mesh, FArchive& Ar)
{
	// The render-data portion of USkeletalMesh::Serialize invokes the editor cooker. Write the
	// common envelope here instead, delegating object and skeleton references to the portable archive.
	Mesh.USkinnedAsset::Serialize(Ar);
	DeclareSkinVersions(Ar);
	const FStripDataFlags Strip(Ar);
	FBoxSphereBounds Bounds = Mesh.GetImportedBounds();
	int32 MaterialCount = Mesh.GetMaterials().Num();
	Ar << Bounds << MaterialCount;
	for (FSkeletalMaterial& Material : Mesh.GetMaterials())
	{
		bool bIncludeImportName = false;
		Ar << Material.MaterialInterface << Material.MaterialSlotName << bIncludeImportName;
		Ar << Material.UVChannelData << Material.OverlayMaterialInterface;
	}
	bool bCooked = true;
	Ar << Mesh.GetRefSkeleton() << bCooked;
}

template <typename T> uint8 InfluenceCount(const T& Vertex)
{
	uint8 Count = 0;
	for (uint16 Weight : Vertex.InfluenceWeights)
	{
		Count += Weight != 0;
	}
	return Count;
}

template <typename T> bool WriteWeights(FSkinSourceWriter& Stream, const T& Vertex, int32 PaletteSize)
{
	const uint8 Count = InfluenceCount(Vertex);
	Stream.Value(Count);
	for (int32 Index = 0; Index < MAX_TOTAL_INFLUENCES; ++Index)
	{
		if (!Vertex.InfluenceWeights[Index])
		{
			continue;
		}
		if (Vertex.InfluenceBones[Index] >= PaletteSize)
		{
			return false;
		}
		Stream.Value(static_cast<uint16>(Vertex.InfluenceBones[Index]));
		Stream.Value(Vertex.InfluenceWeights[Index]);
	}
	return Count != 0 && !Stream.IsError();
}

bool WriteSection(FSkinSourceWriter& Stream, const FSkelMeshSection& Source, const FSkeletalMeshLODModel& Model,
                  const SkinIR::FHeader& Header)
{
	SkinIR::FSection Record;
	Record.Material = Source.MaterialIndex;
	Record.Vertices = Source.NumVertices;
	Record.Triangles = Source.NumTriangles;
	Record.Influences = Source.MaxBoneInfluences;
	// An override may bind more bones per vertex than the base mesh.
	// Every profile shares the section's upper bound and buffer layout.
	for (const auto& Profile : Model.SkinWeightProfiles)
	{
		const auto& Rows = Profile.Value.SkinWeights;
		if (Source.NumVertices < 0 || Source.BaseVertexIndex > uint32(Rows.Num()) ||
		    uint32(Source.NumVertices) > uint32(Rows.Num()) - Source.BaseVertexIndex)
		{
			return false;
		}
		for (int32 Index = 0; Index < Source.NumVertices; ++Index)
		{
			Record.Influences =
			    FMath::Max(Record.Influences, int32(InfluenceCount(Rows[Source.BaseVertexIndex + Index])));
		}
	}
	Record.Flags = (Source.bRecomputeTangent ? SkinIR::Recompute : 0) | (Source.bCastShadow ? SkinIR::Shadows : 0) |
	               (Source.bVisibleInRayTracing ? SkinIR::RayTracing : 0) | (Source.bDisabled ? SkinIR::Disabled : 0);
	Record.Mask = static_cast<uint8>(Source.RecomputeTangentsVertexMaskChannel);
	Record.ClothIndex = Source.CorrespondClothAssetIndex;
	Record.ClothGuid = Source.ClothingData.AssetGuid;
	Record.ClothLod = Source.ClothingData.AssetLodIndex;
	if (!Record.Serialize(Stream, Header) || Source.BoneMap.IsEmpty() || Record.Vertices != Source.SoftVertices.Num())
	{
		return false;
	}
	Stream.Sequence(Source.BoneMap);
	// Encode local overlaps in vertex order to remove map bucket and iteration order from the resource key.
	for (int32 Vertex = 0; Vertex < Record.Vertices; ++Vertex)
	{
		if (const TArray<int32>* Overlaps = Source.OverlappingVertices.Find(Vertex))
		{
			Stream.Sequence(*Overlaps);
		}
		else
		{
			Stream.Value(int32(0));
		}
	}
	Stream.Value(Source.ClothMappingDataLODs.Num());
	for (const auto& Mappings : Source.ClothMappingDataLODs)
	{
		Stream.Value(Mappings.Num());
		for (const FMeshToMeshVertData& Mapping : Mappings)
		{
			Stream.Value(Mapping.PositionBaryCoordsAndDist);
			Stream.Value(Mapping.NormalBaryCoordsAndDist);
			Stream.Value(Mapping.TangentBaryCoordsAndDist);
			for (uint16 Index : Mapping.SourceMeshVertIndices)
			{
				Stream.Value(Index);
			}
			Stream.Value(Mapping.Weight);
		}
	}
	return !Stream.IsError();
}

bool WriteGeometry(FSkinSourceWriter& Stream, const FSkeletalMeshLODModel& Model, const SkinIR::FHeader& Mesh)
{
	Stream.Sequence(Model.RequiredBones);
	Stream.Sequence(Model.ActiveBoneIndices);
	Stream.Sequence(Model.IndexBuffer);
	Stream.Sequence(Model.MeshToImportVertexMap);
	uint32 FirstVertex = 0;
	uint32 FirstIndex = 0;
	for (const FSkelMeshSection& Section : Model.Sections)
	{
		if (Section.BaseVertexIndex != FirstVertex || Section.BaseIndex != FirstIndex ||
		    !WriteSection(Stream, Section, Model, Mesh))
		{
			return false;
		}
		for (const FSoftSkinVertex& Vertex : Section.SoftVertices)
		{
			Stream.Value(Vertex.Position);
			Stream.Value(Vertex.TangentX);
			Stream.Value(Vertex.TangentY);
			Stream.Value(FVector3f(Vertex.TangentZ));
			for (uint32 Channel = 0; Channel < Model.NumTexCoords; ++Channel)
			{
				Stream.Value(Vertex.UVs[Channel]);
			}
			if (Mesh.HasColors)
			{
				Stream.Value(Vertex.Color);
			}
			if (!WriteWeights(Stream, Vertex, Section.BoneMap.Num()))
			{
				return false;
			}
		}
		FirstVertex += Section.SoftVertices.Num();
		FirstIndex += 3 * Section.NumTriangles;
	}
	return FirstVertex == Model.NumVertices && FirstIndex == static_cast<uint32>(Model.IndexBuffer.Num());
}

bool WriteProfiles(FSkinSourceWriter& Stream, const FSkeletalMeshLODModel& Model)
{
	TArray<FName> Names;
	Model.SkinWeightProfiles.GetKeys(Names);
	Names.Sort(FNameLexicalLess());
	Stream.Value(Names.Num());
	for (FName Name : Names)
	{
		const auto& Weights = Model.SkinWeightProfiles.FindChecked(Name).SkinWeights;
		if (Name.IsNone() || static_cast<uint32>(Weights.Num()) != Model.NumVertices)
		{
			return false;
		}
		Stream.Name(Name);
		for (const FSkelMeshSection& Section : Model.Sections)
		{
			for (int32 Index = 0; Index < Section.NumVertices; ++Index)
			{
				if (!WriteWeights(Stream, Weights[Section.BaseVertexIndex + Index], Section.BoneMap.Num()))
				{
					return false;
				}
			}
		}
	}
	return !Stream.IsError();
}

bool WriteAttributes(FSkinSourceWriter& Stream, const FSkeletalMeshLODModel& Model, const FSkeletalMeshLODInfo& Info)
{
	Stream.Value(Info.VertexAttributes.Num());
	for (const FSkeletalMeshVertexAttributeInfo& Attribute : Info.VertexAttributes)
	{
		const FSkeletalMeshModelVertexAttribute* Values = Model.VertexAttributes.Find(Attribute.Name);
		if (!Values || Values->ComponentCount < 1 || Values->ComponentCount > 4 ||
		    Values->Values.Num() != static_cast<int32>(Model.NumVertices) * Values->ComponentCount)
		{
			return false;
		}
		uint8 Mask = 0;
		for (int32 Bit = 0; Bit < UE_ARRAY_COUNT(SkinIR::Platforms); ++Bit)
		{
			if (Attribute.EnabledForRender.GetValueForPlatform(FName(SkinIR::Platforms[Bit])))
			{
				Mask |= static_cast<uint8>(1u << Bit);
			}
		}
		Stream.Name(Attribute.Name);
		Stream.Value(Mask);
		Stream.Value(static_cast<uint8>(Attribute.DataType));
		Stream.Value(Values->ComponentCount);
		Stream.Sequence(Values->Values);
	}
	return !Stream.IsError();
}

bool WriteMorphs(FSkinSourceWriter& Stream, USkeletalMesh& Mesh, int32 LodIndex)
{
	for (UMorphTarget* Target : Mesh.GetMorphTargets())
	{
		if (!Target || !Target->UsesBuiltinMorphTargetCompression())
		{
			return false;
		}
		const TArray<FMorphTargetLODModel>& Models = Target->GetMorphLODModels();
		if (!Models.IsValidIndex(LodIndex))
		{
			Stream.Value(int32(0));
			continue;
		}
		Stream.Sequence(Models[LodIndex].Vertices);
	}
	return !Stream.IsError();
}

// Keep the author's platform overrides independent of the active editor
// platform, renderer settings and streaming manager.
bool GatherSkinStreaming(const USkeletalMesh& Mesh, const SkinIR::FHeader& Header, SkinIR::FStreaming& Streaming)
{
	if (Header.LodCount < 2 || Mesh.NeverStream || Mesh.bGlobalForceMipLevelsToBeResident ||
	    Mesh.GetEnablePerPolyCollision() || Mesh.GetArchetype() != USkeletalMesh::StaticClass()->GetDefaultObject())
	{
		return false;
	}
	const FPerPlatformBool* Support = nullptr;
	const FPerPlatformInt* Maximum = nullptr;
	if (Mesh.GetOverrideLODStreamingSettings())
	{
		Support = &Mesh.GetSupportLODStreaming();
		Maximum = &Mesh.GetMaxNumStreamedLODs();
	}
	else if (const USkeletalMeshLODSettings* Settings = Mesh.GetLODSettings())
	{
		// UE exposes the assigned group's protected properties through
		// reflection. Keep the mesh resident if that schema changes.
		const UClass* Type = Settings->GetClass();
		const FBoolProperty* Override = FindFProperty<FBoolProperty>(Type, TEXT("bOverrideLODStreamingSettings"));
		if (!Override)
		{
			return false;
		}
		if (Override->GetPropertyValue_InContainer(Settings))
		{
			const FStructProperty* Enabled = FindFProperty<FStructProperty>(Type, TEXT("bSupportLODStreaming"));
			const FStructProperty* Count = FindFProperty<FStructProperty>(Type, TEXT("MaxNumStreamedLODs"));
			if (!Enabled || Enabled->Struct != FPerPlatformBool::StaticStruct() || !Count ||
			    Count->Struct != FPerPlatformInt::StaticStruct())
			{
				return false;
			}
			Support = Enabled->ContainerPtrToValuePtr<FPerPlatformBool>(Settings);
			Maximum = Count->ContainerPtrToValuePtr<FPerPlatformInt>(Settings);
		}
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(SkinIR::Platforms); ++Index)
	{
		const FName Target(SkinIR::Platforms[Index]);
		if (!Support)
		{
			Streaming.Limits[Index] = SkinIR::HostDefault;
		}
		else if (Support->GetValueForPlatform(Target))
		{
			Streaming.Limits[Index] =
			    static_cast<uint8>(FMath::Clamp(Maximum->GetValueForPlatform(Target), 0, Header.LodCount - 1));
		}
	}
	return Streaming.IsRequested();
}

bool WriteModel(USkeletalMesh& Mesh, const FSkeletalMeshModel& Model, FSkinSourceWriter& Stream, uint32& SlotVersion,
                FString& Error)
{
	SkinIR::FHeader Header;
	Header.LodCount = Model.LODModels.Num();
	Header.BoneCount = Mesh.GetRefSkeleton().GetNum();
	Header.MaterialCount = Mesh.GetMaterials().Num();
	Header.MorphCount = Mesh.GetMorphTargets().Num();
	Header.ClothCount = Mesh.GetMeshClothingAssets().Num();
	Header.HasColors = Mesh.GetHasVertexColors();
	if (!Mesh.IsMinLodQualityLevelEnable())
	{
		const FPerPlatformInt& Min = Mesh.GetMinLod();
		Header.MobileBias =
		    FMath::Clamp(Min.GetValueForPlatform(TEXT("Mobile")) - Min.GetValueForPlatform(TEXT("Desktop")), 0, 255);
	}
	if (!Header.Serialize(Stream) || Header.LodCount != Mesh.GetLODNum())
	{
		Error = TEXT("Skeletal mesh has invalid source LODs, skeleton or material slots.");
		return false;
	}
	SkinIR::FMeshPolicy Policy;
	const bool bStreamable = GatherSkinStreaming(Mesh, Header, Policy.Streaming);
	bool bNeedsPolicy = false;
	for (int32 Index = 0; Index < Header.LodCount; ++Index)
	{
		const FSkeletalMeshLODInfo* Info = Mesh.GetLODInfo(Index);
		if (!Info)
		{
			Error = TEXT("Missing skeletal mesh LOD build settings.");
			return false;
		}
		const int32 Limit = FMath::Clamp(Info->BuildSettings.BoneInfluenceLimit, 0, SkinIR::MaxVertexInfluences);
		Policy.Influences[Index] = static_cast<uint8>(Limit);
		// Rigid and already limited LODs need no new metadata unless
		// another profile may increase their effective row width.
		const FSkeletalMeshLODModel& Lod = Model.LODModels[Index];
		int32 Width = 0;
		for (const FSkelMeshSection& Section : Lod.Sections)
		{
			Width = FMath::Max(Width, Section.MaxBoneInfluences);
		}
		// The exact profile width is checked while writing each section.
		// Use a conservative bound here to skip an extra profile scan.
		if (!Lod.SkinWeightProfiles.IsEmpty())
		{
			Width = SkinIR::MaxVertexInfluences;
		}
		Policy.Width[Index] = static_cast<uint8>(Width);
		bNeedsPolicy |= Width > (Limit ? Limit : 1);
	}
	SlotVersion = bStreamable ? SkinIR::StreamableVersion : SkinIR::Version;
	if (bNeedsPolicy)
	{
		SlotVersion = bStreamable ? SkinIR::StreamableInfluenceVersion : SkinIR::InfluenceVersion;
	}
	if (!Policy.Serialize(Stream, Header, SlotVersion))
	{
		Error = TEXT("Invalid skeletal mesh streaming or bone influence limits.");
		return false;
	}
	for (const FMeshBoneInfo& Bone : Mesh.GetRefSkeleton().GetRefBoneInfo())
	{
		Stream.Value(Bone.ParentIndex);
	}
	for (int32 Index = 0; Index < Header.LodCount; ++Index)
	{
		const FSkeletalMeshLODModel& Source = Model.LODModels[Index];
		const FSkeletalMeshLODInfo* Info = Mesh.GetLODInfo(Index);
		if (!Info || Source.NumTexCoords > MAX_TEXCOORDS || Source.IndexBuffer.Num() > SkinIR::MaxIndices)
		{
			Error = TEXT("Skeletal mesh imported model is missing a representable LOD.");
			return false;
		}
		const auto& Build = Info->BuildSettings;
		SkinIR::FLod Level;
		Level.Vertices = static_cast<int32>(Source.NumVertices);
		Level.Channels = static_cast<int32>(Source.NumTexCoords);
		Level.Sections = Source.Sections.Num();
		Level.MorphTolerance = Info->MorphTargetPositionErrorTolerance;
		Level.Layout = (Build.bUseFullPrecisionUVs ? SkinIR::FullUV : 0) |
		               (Build.bUseHighPrecisionTangentBasis ? SkinIR::PreciseTangents : 0) |
		               (Build.bUseBackwardsCompatibleF16TruncUVs ? SkinIR::TruncateUV : 0) |
		               (Build.bUseHighPrecisionSkinWeights ? SkinIR::PreciseWeights : 0) |
		               (Mesh.HasHalfEdgeBuffer(Index) ? SkinIR::HalfEdges : 0);
		if (!Level.Serialize(Stream) || !WriteGeometry(Stream, Source, Header) || !WriteProfiles(Stream, Source) ||
		    !WriteAttributes(Stream, Source, *Info) || !WriteMorphs(Stream, Mesh, Index))
		{
			Error =
			    FString::Printf(TEXT("Invalid or oversized skeletal source geometry or deformation at LOD %d."), Index);
			return false;
		}
	}
	return true;
}
} // namespace

bool CompileSkeletalMesh(UObject& Object, FArchive& Properties,
                         TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error)
{
	if (UMorphTarget* Morph = Cast<UMorphTarget>(&Object))
	{
		return WriteMorph(*Morph, Properties, Error);
	}
	USkeletalMesh* Mesh = Cast<USkeletalMesh>(&Object);
	if (!Mesh || Mesh->GetClass() != USkeletalMesh::StaticClass() || !IsInGameThread())
	{
		Error = TEXT("Skeletal source requires an engine skeletal mesh on the editor game thread.");
		return false;
	}
	if (Mesh->IsCompiling())
	{
		FAssetCompilingManager::Get().FinishCompilationForObjects({Mesh});
	}
	if (Mesh->IsCompiling())
	{
		Error = TEXT("Skeletal mesh compilation did not finish before portable collection.");
		return false;
	}
	WriteSkeletalProperties(*Mesh, Properties);
	if (!Mesh->IsTemplate())
	{
		const FSkeletalMeshModel* Model = Mesh->GetImportedModel();
		if (!Model)
		{
			Error = TEXT("A portable skeletal mesh needs its imported model.");
			return false;
		}
		ModContent::FResourceSlot Slot;
		Slot.Kind = TEXT("SkeletalMesh");
		FSkinSourceWriter Stream(Slot.Input);
		if (!WriteModel(*Mesh, *Model, Stream, Slot.Version, Error))
		{
			return false;
		}
		// The standard LOD and deformation records above remain the complete fallback on mobile.
		FSkeletalMeshRenderData* Render = Mesh->GetResourceForRendering();
		if (Render && Render->NaniteResourcesPtr.IsValid() && Render->HasValidNaniteData())
		{
			if (!StaticMeshCompiler::GatherNaniteHierarchy(*Mesh, *Render->NaniteResourcesPtr.Get(), Stream, Error))
			{
				return false;
			}
		}
		else if (Mesh->IsNaniteEnabled())
		{
			Error = TEXT("Skinned Nanite geometry is enabled but the compiled hierarchy is unavailable.");
			return false;
		}
		else
		{
			Stream.Value(uint8(0));
		}
		if (Stream.IsError() || !AddResource(MoveTemp(Slot)))
		{
			return false;
		}
	}
	int32 LegacyObjectCount = 0;
	Properties << LegacyObjectCount;
	if (Mesh->GetEnablePerPolyCollision())
	{
		UBodySetup* Collision = Mesh->GetBodySetup();
		Properties << Collision;
	}
	return !Properties.IsError();
}
} // namespace Mod::Editor
