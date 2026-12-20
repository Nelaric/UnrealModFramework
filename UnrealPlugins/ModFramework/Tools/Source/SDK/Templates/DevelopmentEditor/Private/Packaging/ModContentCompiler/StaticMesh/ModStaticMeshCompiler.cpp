// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshCompiler.cpp
 * @brief Resolves the editor's reduced geometry to typed vertex attributes and package symbols.
 */
#include "ModStaticMeshCompiler.h"

#include "ModStaticMeshFormat.h"
#include "ModStaticMeshLighting.h"
#include "ModStaticMeshNanite.h"
#include "AI/Navigation/NavCollisionBase.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSourceData.h"
#include "Engine/StaticMeshSocket.h"
#include "PhysicsEngine/BodySetup.h"
#include "Serialization/MemoryWriter.h"
#include "SpeedTreeWind.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshResources.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/RenderingObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"

namespace Mod::Editor
{
namespace StaticMeshCompiler
{
using namespace ModContent::StaticMeshIR;

static bool GatherSections(FArchive& Ar, const FHeader& Header, const FLod& Lod, const FStaticMeshLODResources& Source)
{
	for (const FStaticMeshSection& Section : Source.Sections)
	{
		FSection Descriptor;
		Descriptor.MaterialIndex = Section.MaterialIndex;
		Descriptor.FirstIndex = Section.FirstIndex;
		Descriptor.TriangleCount = Section.NumTriangles;
		Descriptor.Flags = (Section.bEnableCollision ? Collision : 0) | (Section.bCastShadow ? Shadow : 0) |
		                   (Section.bForceOpaque ? Opaque : 0) | (Section.bVisibleInRayTracing ? Visible : 0) |
		                   (Section.bAffectDistanceFieldLighting ? DistanceLighting : 0);
		if (!Descriptor.Serialize(Ar, Header, Lod))
		{
			return false;
		}
	}
	return true;
}

// A commandlet can discard the extra index buffers when the authoring
// RHI does not need them. Generated LODs inherit the build options of the
// source geometry from which they were reduced.
static bool WantsReversedIndices(const UStaticMesh& Mesh, int32 Index)
{
	const TArray<FStaticMeshSourceModel>& Models = Mesh.GetSourceModels();
	while (Models.IsValidIndex(Index))
	{
		if (Index == 0 || Mesh.IsMeshDescriptionValid(Index))
		{
			return Models[Index].BuildSettings.bBuildReversedIndexBuffer;
		}
		const int32 Base = Models[Index].ReductionSettings.BaseLODModel;
		Index = Base >= 0 && Base < Index ? Base : 0;
	}
	return false;
}

static bool GatherGeometry(FArchive& Ar, const FHeader& Header, const FStaticMeshLODResources& Source,
                           const FPerPlatformFloat& ScreenSize, bool bReversed)
{
	// Reductions and lightmap UV generation may create geometry absent from the imported MeshDescription.
	// Decode the editor's resolved topology instead of shipping an editor vertex/index buffer or RHI data.
	const FStaticMeshVertexBuffers& Buffers = Source.VertexBuffers;
	const FStaticMeshVertexBuffer& Attributes = Buffers.StaticMeshVertexBuffer;
	const uint32 Count = Buffers.PositionVertexBuffer.GetNumVertices();
	const uint32 ColorsCount = Buffers.ColorVertexBuffer.GetNumVertices();
	if (Count > MaxVertices || Attributes.GetNumVertices() != Count || (ColorsCount > 0 && ColorsCount != Count) ||
	    Attributes.GetNumTexCoords() > MaxUvs)
	{
		return false;
	}
	FLod Lod;
	Lod.VertexCount = static_cast<int32>(Count);
	Lod.UvCount = static_cast<uint8>(Attributes.GetNumTexCoords());
	Lod.SectionCount = Source.Sections.Num();
	Lod.IndexCount = Source.IndexBuffer.GetNumIndices();
	Lod.MaxDeviation = Source.MaxDeviation;
	Lod.SourceBounds = Source.SourceMeshBounds;
	Lod.Layout = (Attributes.GetUseFullPrecisionUVs() ? FullUV : 0) |
	             (Attributes.GetUseHighPrecisionTangentBasis() ? HighTangents : 0) | (ColorsCount ? Colors : 0) |
	             (bReversed ? Reversed : 0) | (Source.bHasDepthOnlyIndices ? Depth : 0);
	for (int32 Target = 0; Target < UE_ARRAY_COUNT(Platforms); ++Target)
	{
		Lod.ScreenSizes[Target] = ScreenSize.GetValueForPlatform(FName(Platforms[Target]));
	}
	if (!Lod.Serialize(Ar) || !GatherSections(Ar, Header, Lod, Source))
	{
		return false;
	}
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		FStaticMeshBuildVertex Vertex{};
		Vertex.Position = Buffers.PositionVertexBuffer.VertexPosition(Index);
		Vertex.TangentX = FVector3f(Attributes.VertexTangentX(Index));
		Vertex.TangentY = Attributes.VertexTangentY(Index);
		Vertex.TangentZ = FVector3f(Attributes.VertexTangentZ(Index));
		if (ColorsCount)
		{
			Vertex.Color = Buffers.ColorVertexBuffer.VertexColor(Index);
		}
		for (int32 Channel = 0; Channel < Lod.UvCount; ++Channel)
		{
			Vertex.UVs[Channel] = Attributes.GetVertexUV(Index, Channel);
		}
		if (!TransferVertex(Ar, Lod, Vertex))
		{
			return false;
		}
	}
	const FIndexArrayView Indices = Source.IndexBuffer.GetArrayView();
	if (Indices.Num() != Lod.IndexCount)
	{
		return false;
	}
	for (int32 Index = 0; Index < Indices.Num(); ++Index)
	{
		uint32 Vertex = Indices[Index];
		if (Vertex >= Count)
		{
			return false;
		}
		Ar << Vertex;
	}
	return !Ar.IsError();
}

// Keep the group and per-platform overrides independent of the
// authoring machine's streaming manager and cooked platform settings.
static void GatherStreaming(const UStaticMesh& Mesh, const FHeader& Header, FStreaming& Streaming)
{
	Streaming.Group = Mesh.LODGroup.ToString().ToLower();
	if (Header.LodCount < 2 || Mesh.NeverStream || Mesh.bAllowCPUAccess || Mesh.bGlobalForceMipLevelsToBeResident ||
	    Mesh.GetArchetype() != UStaticMesh::StaticClass()->GetDefaultObject())
	{
		return;
	}
	for (int32 Target = 0; Target < UE_ARRAY_COUNT(Platforms); ++Target)
	{
		const int32 Limit = Mesh.NumStreamedLODs.GetValueForPlatform(FName(Platforms[Target]));
		Streaming.Limits[Target] =
		    Limit < 0 ? GroupDefault : static_cast<uint8>(FMath::Min(Limit, Header.LodCount - 1));
	}
}

static bool GatherResource(UStaticMesh& Mesh, ModContent::FResourceSlot& Slot, FString& Error)
{
	UStaticMesh* Pending[] = {&Mesh};
	FStaticMeshCompilingManager::Get().FinishCompilation(Pending);
	FinishMeshLighting(Mesh);
	FStaticMeshRenderData* Data = Mesh.GetRenderData();
	if (!Data || (Data->RayTracingProxy && !Data->RayTracingProxy->bUsingRenderingLODs))
	{
		Error = TEXT("A static mesh needs resolved LODs and a shared geometry ray tracing proxy.");
		return false;
	}

	Slot.Kind = TEXT("StaticMesh");
	FMemoryWriter Ar(Slot.Input, true);
	FHeader Header;
	Header.Bounds = Data->Bounds;
	Header.MaterialCount = Mesh.GetStaticMaterials().Num();
	Header.LodCount = Data->LODResources.Num();
	Header.Flags = (Data->bLODsShareStaticLighting ? SharedLighting : 0) |
	               (Mesh.bSupportUniformlyDistributedSampling ? Sampling : 0) |
	               (Mesh.bSupportRayTracing ? EMeshFlags::RayTracing : 0) |
	               (Data->bHasNaniteFallbackMesh ? Fallback : 0);
	if (!GEngine || !GEngine->UseStaticMeshMinLODPerQualityLevels)
	{
		const FPerPlatformInt& Minimum = Mesh.GetMinLOD();
		Header.MobileBias = FMath::Clamp(
		    Minimum.GetValueForPlatform(TEXT("Mobile")) - Minimum.GetValueForPlatform(TEXT("Desktop")), 0, 255);
	}
	if (!Header.Serialize(Ar))
	{
		Error = TEXT("Invalid static mesh bounds, material table or LOD count.");
		return false;
	}
	FStreaming Streaming;
	GatherStreaming(Mesh, Header, Streaming);
	if (!Streaming.Serialize(Ar, Header))
	{
		Error = TEXT("Invalid static mesh LOD group or streaming limits for ") + Mesh.GetPathName();
		return false;
	}
	for (int32 Index = 0; Index < Header.LodCount; ++Index)
	{
		const FStaticMeshLODResources& Source = Data->LODResources[Index];
		const bool bReversed = Source.bHasReversedIndices || WantsReversedIndices(Mesh, Index);
		if (!GatherGeometry(Ar, Header, Source, Data->ScreenSize[Index], bReversed))
		{
			Error = FString::Printf(TEXT("Cannot resolve static mesh geometry for LOD %d."), Index);
			return false;
		}
	}
	return GatherMeshNanite(Mesh, *Data, Ar, Error) && GatherMeshLighting(*Data, Ar, Error);
}

static void ExportReferences(UStaticMesh& Mesh, FArchive& Ar)
{
	Mesh.UObject::Serialize(Ar);
	Ar.UsingCustomVersion(FEditorObjectVersion::GUID);
	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);
	Ar.UsingCustomVersion(FRenderingObjectVersion::GUID);
	Ar.UsingCustomVersion(FReleaseObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5ReleaseStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);

	// Exclude editor and cook-only fields on every target. Render data is inserted after the sockets.
	uint8 Strip = 5;
	uint8 ClassStrip = 0;
	bool bCooked = true;
	UObject* Body = Mesh.GetBodySetup();
	UObject* Navigation = Mesh.GetNavCollision();
	FGuid Lighting = Mesh.GetLightingGuid();
	Ar << Strip << ClassStrip << bCooked << Body << Navigation << Lighting << Mesh.Sockets;
}

// The installed Engine exports the wind accessors, but not its archive
// operator. Emit only the authored fields, never the live simulation,
// shader table or compiler-dependent padding of the parameter structs.
static bool ExportWind(const FSpeedTreeWind& Wind, FArchive& Ar)
{
	static_assert(FSpeedTreeWind::NUM_WIND_OPTIONS == WindOptionCount);
	static_assert(FSpeedTreeWind::NUM_WIND_POINTS_IN_CURVE == 10 && FSpeedTreeWind::NUM_OSC_COMPONENTS == 10 &&
	              FSpeedTreeWind::NUM_BRANCH_LEVELS == 2 && FSpeedTreeWind::NUM_LEAF_GROUPS == 2);
	const auto& Params = Wind.GetParams();
	// Collect named fields first so an invalid curve never produces a
	// shortened block that shifts the material table.
	float Values[WindParameterCount];
	int32 Count = 0;
	auto Write = [&](float Value)
	{
		if (Count < WindParameterCount)
		{
			Values[Count] = Value;
		}
		++Count;
	};
	auto Curve = [&](const auto& Points)
	{
		for (float Value : Points)
		{
			Write(Value);
		}
	};
	Write(Params.m_fStrengthResponse);
	Write(Params.m_fDirectionResponse);
	Write(Params.m_fAnchorOffset);
	Write(Params.m_fAnchorDistanceScale);
	for (const auto& Frequency : Params.m_afFrequencies)
	{
		Curve(Frequency);
	}
	Write(Params.m_fGlobalHeight);
	Write(Params.m_fGlobalHeightExponent);
	Curve(Params.m_afGlobalDistance);
	Curve(Params.m_afGlobalDirectionAdherence);
	for (const auto& Branch : Params.m_asBranch)
	{
		Curve(Branch.m_afDistance);
		Curve(Branch.m_afDirectionAdherence);
		Curve(Branch.m_afWhip);
		Write(Branch.m_fTurbulence);
		Write(Branch.m_fTwitch);
		Write(Branch.m_fTwitchFreqScale);
	}
	for (const auto& Leaf : Params.m_asLeaf)
	{
		Curve(Leaf.m_afRippleDistance);
		Curve(Leaf.m_afTumbleFlip);
		Curve(Leaf.m_afTumbleTwist);
		Curve(Leaf.m_afTumbleDirectionAdherence);
		Curve(Leaf.m_afTwitchThrow);
		Write(Leaf.m_fTwitchSharpness);
		Write(Leaf.m_fRollMaxScale);
		Write(Leaf.m_fRollMinScale);
		Write(Leaf.m_fRollSpeed);
		Write(Leaf.m_fRollSeparation);
		Write(Leaf.m_fLeewardScalar);
	}
	Curve(Params.m_afFrondRippleDistance);
	Write(Params.m_fFrondRippleTile);
	Write(Params.m_fFrondRippleLightingScalar);
	Write(Params.m_fRollingNoiseSize);
	Write(Params.m_fRollingNoiseTwist);
	Write(Params.m_fRollingNoiseTurbulence);
	Write(Params.m_fRollingNoisePeriod);
	Write(Params.m_fRollingNoiseSpeed);
	Write(Params.m_fRollingBranchFieldMin);
	Write(Params.m_fRollingBranchLightingAdjust);
	Write(Params.m_fRollingBranchVerticalOffset);
	Write(Params.m_fRollingLeafRippleMin);
	Write(Params.m_fRollingLeafTumbleMin);
	Write(Params.m_fGustFrequency);
	Write(Params.m_fGustStrengthMin);
	Write(Params.m_fGustStrengthMax);
	Write(Params.m_fGustDurationMin);
	Write(Params.m_fGustDurationMax);
	Write(Params.m_fGustRiseScalar);
	Write(Params.m_fGustFallScalar);

	const float* Anchor = Wind.GetBranchAnchor();
	float Length = Wind.GetMaxBranchLength();
	if (Count != WindParameterCount || !Anchor || !FMath::IsFinite(Length) || Length < 0.f ||
	    !FMath::IsFinite(Anchor[0]) || !FMath::IsFinite(Anchor[1]) || !FMath::IsFinite(Anchor[2]))
	{
		return false;
	}
	for (float Value : Values)
	{
		if (!FMath::IsFinite(Value))
		{
			return false;
		}
	}
	for (float Value : Values)
	{
		Ar << Value;
	}
	for (int32 I = 0; I < WindOptionCount; ++I)
	{
		bool bEnabled = Wind.IsOptionEnabled(static_cast<FSpeedTreeWind::EOptions>(I));
		Ar << bEnabled;
	}
	// UE stores the three float coordinates as a double-precision FVector.
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double Coordinate = Anchor[Axis];
		Ar << Coordinate;
	}
	Ar << Length;
	return !Ar.IsError();
}

static void ExportMaterials(UStaticMesh& Mesh, FArchive& Ar)
{
	int32 MaterialCount = Mesh.GetStaticMaterials().Num();
	Ar << MaterialCount;
	for (FStaticMaterial& Material : Mesh.GetStaticMaterials())
	{
		// FStaticMaterial's stream operator is private to the Engine binary on installed editor builds.
		Ar << Material.MaterialInterface << Material.MaterialSlotName << Material.UVChannelData;
		Ar << Material.OverlayMaterialInterface;
	}
}
} // namespace StaticMeshCompiler

bool CompileStaticMesh(UObject& Object, FArchive& Properties,
                       TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error)
{
	UStaticMesh* Mesh = Cast<UStaticMesh>(&Object);
	if (!Mesh || Mesh->GetClass() != UStaticMesh::StaticClass() || Mesh->IsTemplate())
	{
		Error = TEXT("The static mesh adapter requires a concrete UStaticMesh asset.");
		return false;
	}

	ModContent::FResourceSlot Slot;
	if (!StaticMeshCompiler::GatherResource(*Mesh, Slot, Error))
	{
		return false;
	}
	StaticMeshCompiler::ExportReferences(*Mesh, Properties);
	if (Properties.IsError() || !AddResource(MoveTemp(Slot)))
	{
		Error = TEXT("Cannot attach the static mesh resource to the portable export.");
		return false;
	}
	bool bHasWind = Mesh->SpeedTreeWind.IsValid();
	Properties << bHasWind;
	if (bHasWind && !StaticMeshCompiler::ExportWind(*Mesh->SpeedTreeWind, Properties))
	{
		Error = TEXT("Invalid SpeedTree wind data on static mesh ") + Mesh->GetPathName();
		return false;
	}
	StaticMeshCompiler::ExportMaterials(*Mesh, Properties);
	if (Properties.IsError())
	{
		Error = TEXT("Invalid static mesh material references.");
		return false;
	}
	return true;
}
} // namespace Mod::Editor
