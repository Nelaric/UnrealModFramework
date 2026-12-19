// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshBuilder.cpp
 * @brief Builds native skeletal mesh and deformation resources.
 * @details UE serializers consume initialized, bounded CPU data.
 */
#include "ModSkeletalMeshBuilder.h"

#include "Animation/MorphTarget.h"
#include "Animation/SkinWeightProfile.h"
#include "Misc/Crc.h"
#include "ModExternalBulk.h"
#include "ModSkeletalMeshAvailability.h"
#include "ModSkeletalMeshStreaming.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SkeletalMesh/ModSkeletalMeshFormat.h"
#include "StaticMesh/ModStaticMeshResources.h"

namespace ModContent
{
namespace SkinBuilder
{
using namespace SkeletalMeshIR;

/// Validates all source counts before allocating native arrays.
class FSource final : public FMemoryReaderView
{
public:
	explicit FSource(TConstArrayView<uint8> Bytes) : FMemoryReaderView(Bytes, true)
	{
	}

	bool Available(int64 Size)
	{
		return !IsError() && Size >= 0 && Size <= TotalSize() - Tell();
	}

	bool Count(int32& Out, int32 Max, int32 MinimumSize)
	{
		*this << Out;
		return Out >= 0 && Out <= Max && Available(int64(Out) * MinimumSize);
	}

	template <typename T> bool Array(TArray<T>& Values, int32 Max)
	{
		static_assert(std::is_arithmetic_v<T> && PLATFORM_LITTLE_ENDIAN);
		int32 Length = 0;
		if (!Count(Length, Max, sizeof(T)))
		{
			return false;
		}
		Values.SetNumUninitialized(Length);
		Serialize(Values.GetData(), int64(Length) * sizeof(T));
		return !IsError();
	}

	bool Name(FName& Out)
	{
		int32 Length = 0;
		if (!Count(Length, NAME_SIZE - 1, 1) || Length == 0)
		{
			return false;
		}
		ANSICHAR Text[NAME_SIZE];
		Serialize(Text, Length);
		const FUTF8ToTCHAR Decoded(Text, Length);
		const FString NameText(Decoded.Length(), Decoded.Get());
		const FTCHARToUTF8 RoundTrip(*NameText);
		if (RoundTrip.Length() != Length || FMemory::Memcmp(RoundTrip.Get(), Text, Length) != 0 ||
		    !FName::IsValidXName(NameText, INVALID_NAME_CHARACTERS))
		{
			return false;
		}
		Out = FName(*NameText);
		return !Out.IsNone();
	}
};

/// Bounds resident and streamed data together. Bulk names stay strings.
class FBufferWriter : public FMemoryWriter
{
public:
	FBufferWriter(TArray<uint8>& Storage, const TArray<uint8>& InBulk, int64 Reserved)
	    : FMemoryWriter(Storage, true), Bulk(InBulk), Limit(MaxBytes - Reserved)
	{
		SetFilterEditorOnly(true);
		SetCustomVersions(FCurrentCustomVersions::GetAll());
	}

	void Serialize(void* Source, int64 Length) override
	{
		if (IsError() || Length < 0 || Length > Limit - Bulk.Num() - Tell())
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Source, Length);
	}

	void Strip(uint8 ClassBits = 0, bool bHasRenderData = true)
	{
		// Omit editor and cook-only fields. Child resources can independently omit visual data.
		uint8 Global = bHasRenderData ? 5 : 7;
		*this << Global << ClassBits;
	}

private:
	const TArray<uint8>& Bulk;
	const int64 Limit;
};

/// Replaces resident name strings with native two-word fixups.
class FOutput final : public FBufferWriter
{
public:
	explicit FOutput(FResourceArtifact& Artifact) : FBufferWriter(Artifact.Bytes, Artifact.Bulk, 0), Result(Artifact)
	{
	}

	using FBufferWriter::operator<<;

	FArchive& operator<<(FName& Name) override
	{
		if (IsError() || Result.Relocations.Num() >= MaxResourceFixups - Result.BulkOffsets.Num())
		{
			SetError();
			return *this;
		}
		const int32 Index = Result.Names.AddUnique(Name.GetPlainNameString());
		Result.Relocations.Add({static_cast<int32>(Tell()), ERelocation::Name, Index, Name.GetNumber()});
		uint64 Empty = 0;
		return *this << Empty;
	}

	/// Encode one LOD once to measure its target-specific byte count.
	bool WriteExternalLod(TFunctionRef<bool(FBufferWriter&)> Encode)
	{
		TArray<uint8> Payload;
		FBufferWriter Writer(Payload, Result.Bulk, Tell() + sizeof(uint32) + ExternalBulkHeaderSize);
		if (!Encode(Writer) || Writer.IsError() || Writer.Tell() != Payload.Num())
		{
			return false;
		}
		uint32 Size = static_cast<uint32>(Payload.Num());
		*this << Size;
		auto Append = [&](FArchive& Destination)
		{
			Destination.Serialize(Payload.GetData(), Payload.Num());
			return !Destination.IsError();
		};
		return WriteExternalBulk(*this, Result, Payload.Num(), Append);
	}

private:
	FResourceArtifact& Result;
};

/// Release transient geometry before processing the next LOD.
struct FLevel
{
	FSkeletalMeshLODRenderData Render{false};
	TArray<uint32> Indices;
	TArray<FSkinWeightInfo> Weights;
	TArray<FColor> Colors;
	int32 OverlapCount = 0;
	int32 ClothEntries = 0;
	int32 MaxInfluences = 0;
	bool bWideIndices = false;
};

bool ReadBones(FSource& Source, FLevel& Level, TConstArrayView<int32> Parents)
{
	TArray<FBoneIndexType>& Required = Level.Render.RequiredBones;
	TArray<FBoneIndexType>& Active = Level.Render.ActiveBoneIndices;
	if (!Source.Array(Required, Parents.Num()) || !Source.Array(Active, Parents.Num()) || Required.IsEmpty() ||
	    Active.IsEmpty())
	{
		return false;
	}
	TBitArray<> Present(false, Parents.Num());
	int32 Last = INDEX_NONE;
	for (int32 Index : Required)
	{
		if (Index <= Last || Index >= Parents.Num() || (Index && !Present[Parents[Index]]))
		{
			return false;
		}
		Present[Index] = true;
		Last = Index;
	}
	for (int32 Index : Active)
	{
		if (Index >= Parents.Num() || !Present[Index])
		{
			return false;
		}
		Present[Index] = false;
	}
	return true;
}

bool ReadOverlaps(FSource& Source, FLevel& Level, FSkelMeshRenderSection& Section)
{
	TMap<int32, TArray<int32>> Overlaps;
	const int32 Count = static_cast<int32>(Section.NumVertices);
	for (int32 Vertex = 0; Vertex < Count; ++Vertex)
	{
		TArray<int32> Local;
		if (!Source.Array(Local, FMath::Min(Count, 8 * MaxVertices - Level.OverlapCount)))
		{
			return false;
		}
		if (!Local.IsEmpty())
		{
			for (int32 Other : Local)
			{
				if (Other < 0 || Other >= Count || Other == Vertex)
				{
					return false;
				}
			}
			Level.OverlapCount += Local.Num();
			Overlaps.Add(Vertex, MoveTemp(Local));
		}
	}
	Section.DuplicatedVerticesBuffer.Init(Count, Overlaps);
	return true;
}

bool ReadCloth(FSource& Source, FLevel& Level, FSkelMeshRenderSection& Section)
{
	int32 Levels = 0;
	if (!Source.Count(Levels, MaxLods, sizeof(int32)))
	{
		return false;
	}
	Section.ClothMappingDataLODs.SetNum(Levels);
	int32 Stride = 0;
	for (auto& Mappings : Section.ClothMappingDataLODs)
	{
		int32 Count = 0;
		if (!Source.Count(Count, MaxVertices - Level.ClothEntries, 60) ||
		    (Count && Count != int32(Section.NumVertices) && Count != int32(Section.NumVertices) * 5) ||
		    (&Mappings != &Section.ClothMappingDataLODs[0] && Count != Stride))
		{
			return false;
		}
		Level.ClothEntries += Count;
		Stride = Count;
		Mappings.SetNum(Count);
		for (FMeshToMeshVertData& Mapping : Mappings)
		{
			Source << Mapping.PositionBaryCoordsAndDist << Mapping.NormalBaryCoordsAndDist
			       << Mapping.TangentBaryCoordsAndDist;
			for (uint16& Index : Mapping.SourceMeshVertIndices)
			{
				Source << Index;
			}
			Source << Mapping.Weight;
			Mapping.Padding = 0;
			if (Source.IsError() || Mapping.PositionBaryCoordsAndDist.ContainsNaN() ||
			    Mapping.NormalBaryCoordsAndDist.ContainsNaN() || Mapping.TangentBaryCoordsAndDist.ContainsNaN() ||
			    !FMath::IsFinite(Mapping.Weight))
			{
				return false;
			}
		}
	}
	return Section.HasClothingData() == Section.ClothingData.IsValid();
}

bool ReadWeights(FSource& Source, const FSkelMeshRenderSection& Section, bool bPrecise, FSkinWeightInfo& Weights)
{
	uint8 Count = 0;
	Source << Count;
	if (Count == 0 || Count > Section.MaxBoneInfluences || !Source.Available(4 * Count))
	{
		return false;
	}
	uint32 Sum = 0;
	uint32 Packed = 0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		uint16& Weight = Weights.InfluenceWeights[Index];
		Source << Weights.InfluenceBones[Index] << Weight;
		if (!Weight || Weights.InfluenceBones[Index] >= Section.BoneMap.Num())
		{
			return false;
		}
		Sum += Weight;
		if (!bPrecise)
		{
			// Quantize accumulated endpoints so the final normalized vector sums to exactly 255.
			const uint32 Endpoint = (Sum * 255u + 32767u) / 65535u;
			Weight = static_cast<uint16>((Endpoint - Packed) * 257u);
			Packed = Endpoint;
		}
	}
	return Sum == MAX_uint16;
}

bool ReadVertex(FSource& Source, const FLod& Lod, const FSkelMeshRenderSection& Section, FLevel& Level, int32 Index)
{
	FVector3f X, Y, Z;
	auto& Buffers = Level.Render.StaticVertexBuffers;
	FVector3f& Position = Buffers.PositionVertexBuffer.VertexPosition(Index);
	Source << Position << X << Y << Z;
	if (Source.IsError() || Position.ContainsNaN() || X.ContainsNaN() || Y.ContainsNaN() || Z.ContainsNaN() ||
	    X.GetAbsMax() > 1.01f || Y.GetAbsMax() > 1.01f || Z.GetAbsMax() > 1.01f)
	{
		return false;
	}
	Buffers.StaticMeshVertexBuffer.SetVertexTangents(Index, X, Y, Z);
	for (int32 Channel = 0; Channel < Lod.Channels; ++Channel)
	{
		FVector2f UV;
		Source << UV;
		if (Source.IsError() || UV.ContainsNaN() || (!(Lod.Layout & FullUV) && UV.GetAbsMax() > 65504.f))
		{
			return false;
		}
		Buffers.StaticMeshVertexBuffer.SetVertexUV(Index, Channel, UV, (Lod.Layout & TruncateUV) != 0);
	}
	if (!Level.Colors.IsEmpty())
	{
		Source << Level.Colors[Index];
	}
	return ReadWeights(Source, Section, (Lod.Layout & PreciseWeights) != 0, Level.Weights[Index]);
}

bool ReadSections(FSource& Source, const FHeader& Header, const FLod& Lod, const FModPlatformProfile& Profile,
                  FLevel& Level)
{
	TBitArray<> Active(false, Header.BoneCount);
	for (int32 Bone : Level.Render.ActiveBoneIndices)
	{
		Active[Bone] = true;
	}
	int32 FirstVertex = 0;
	int32 FirstIndex = 0;
	Level.Render.RenderSections.Reserve(Lod.Sections);
	for (int32 SectionId = 0; SectionId < Lod.Sections; ++SectionId)
	{
		FSection Record;
		if (!Record.Serialize(Source, Header) || Record.Vertices > Lod.Vertices - FirstVertex ||
		    Record.Triangles > uint32(Level.Indices.Num() - FirstIndex) / 3u)
		{
			return false;
		}
		const int32 EndVertex = FirstVertex + Record.Vertices;
		const int32 EndIndex = FirstIndex + 3 * Record.Triangles;
		for (int32 Index = FirstIndex; Index < EndIndex; ++Index)
		{
			const uint32 Vertex = Level.Indices[Index];
			if (Vertex < uint32(FirstVertex) || Vertex >= uint32(EndVertex))
			{
				return false;
			}
		}
		auto& Section = Level.Render.RenderSections.AddDefaulted_GetRef();
		Section.BaseVertexIndex = FirstVertex;
		Section.BaseIndex = FirstIndex;
		Section.NumVertices = Record.Vertices;
		Section.NumTriangles = Record.Triangles;
		Section.MaterialIndex = Record.Material;
		Section.MaxBoneInfluences = Record.Influences;
		Section.bRecomputeTangent = (Record.Flags & Recompute) != 0;
		Section.bCastShadow = (Record.Flags & Shadows) != 0;
		Section.bVisibleInRayTracing = (Record.Flags & SkeletalMeshIR::RayTracing) != 0;
		Section.bDisabled = (Record.Flags & Disabled) != 0;
		Section.RecomputeTangentsVertexMaskChannel = static_cast<ESkinVertexColorChannel>(Record.Mask);
		Section.CorrespondClothAssetIndex = Record.ClothIndex;
		Section.ClothingData.AssetGuid = Record.ClothGuid;
		Section.ClothingData.AssetLodIndex = Record.ClothLod;
		const int32 Limit = FMath::Min(Header.BoneCount, Profile.MaxSkinBones);
		if (!Source.Array(Section.BoneMap, Limit) || Section.BoneMap.IsEmpty())
		{
			return false;
		}
		for (int32 Bone : Section.BoneMap)
		{
			if (!Active.IsValidIndex(Bone) || !Active[Bone])
			{
				return false;
			}
		}
		Level.bWideIndices |= Section.BoneMap.Num() > 256;
		Level.MaxInfluences = FMath::Max(Level.MaxInfluences, Record.Influences);
		if (!ReadOverlaps(Source, Level, Section) || !ReadCloth(Source, Level, Section))
		{
			return false;
		}
		for (int32 Vertex = FirstVertex; Vertex < EndVertex; ++Vertex)
		{
			if (!ReadVertex(Source, Lod, Section, Level, Vertex))
			{
				return false;
			}
		}
		FirstVertex = EndVertex;
		FirstIndex = EndIndex;
	}
	return FirstVertex == Lod.Vertices && FirstIndex == Level.Indices.Num();
}

bool BuildSkin(FLevel& Level, const FLod& Lod, const FModPlatformProfile& Profile)
{
	if (Level.MaxInfluences > EXTRA_BONE_INFLUENCES &&
	    (!Profile.bUnlimitedBoneInfluences || Profile.UnlimitedInfluencesThreshold >= MAX_TOTAL_INFLUENCES))
	{
		return false;
	}
	auto& Skin = Level.Render.SkinWeightVertexBuffer;
	Skin.SetNeedsCPUAccess(true);
	Skin.SetUse16BitBoneIndex(Level.bWideIndices);
	Skin.SetUse16BitBoneWeight((Lod.Layout & PreciseWeights) != 0);
	Skin.SetMaxBoneInfluences(Level.MaxInfluences);
	// A target which would silently truncate influences must reject this section instead.
	if (Skin.GetMaxBoneInfluences() < uint32(Level.MaxInfluences) ||
	    (Skin.GetVariableBonesPerVertex() && !Profile.bUnlimitedBoneInfluences))
	{
		return false;
	}
	if (Skin.GetVariableBonesPerVertex())
	{
		// Variable skin weights use the upper 24 bits of a lookup word as a byte address.
		uint64 Bytes = 0;
		for (const auto& Vertex : Level.Weights)
		{
			for (uint16 Weight : Vertex.InfluenceWeights)
			{
				if (Weight)
				{
					Bytes += Skin.GetBoneIndexAndWeightByteSize();
				}
			}
		}
		if (Bytes > (1ull << 24))
		{
			return false;
		}
	}
	Skin = Level.Weights;
	return Skin.GetNumVertices() == uint32(Lod.Vertices);
}

bool ReadGeometry(FSource& Source, const FHeader& Mesh, const FLod& Lod, const FModPlatformProfile& Profile,
                  FLevel& Level)
{
	TArray<int32> ImportMap;
	if (!Source.Array(Level.Indices, MaxIndices) || Level.Indices.IsEmpty() || !Source.Array(ImportMap, Lod.Vertices) ||
	    (!ImportMap.IsEmpty() && ImportMap.Num() != Lod.Vertices) ||
	    !Source.Available(int64(Lod.Vertices) * (57 + 8 * Lod.Channels + 4 * Mesh.HasColors)))
	{
		return false;
	}
	auto& Buffers = Level.Render.StaticVertexBuffers;
	Buffers.PositionVertexBuffer.Init(Lod.Vertices);
	Buffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs((Lod.Layout & FullUV) != 0);
	Buffers.StaticMeshVertexBuffer.SetUseHighPrecisionTangentBasis((Lod.Layout & PreciseTangents) != 0);
	Buffers.StaticMeshVertexBuffer.Init(Lod.Vertices, Lod.Channels);
	if (Mesh.HasColors)
	{
		Level.Colors.SetNumUninitialized(Lod.Vertices);
	}
	Level.Weights.SetNumZeroed(Lod.Vertices);
	if (!ReadSections(Source, Mesh, Lod, Profile, Level) || !BuildSkin(Level, Lod, Profile))
	{
		return false;
	}
	Level.Render.MultiSizeIndexContainer.RebuildIndexBuffer(Lod.Vertices < MAX_uint16 ? 2 : 4, Level.Indices);
	if (Mesh.HasColors)
	{
		Buffers.ColorVertexBuffer.InitFromColorArray(Level.Colors);
	}
	return true;
}

void WriteCloth(FArchive& Ar, FSkeletalMeshLODRenderData& Render)
{
	TArray<FMeshToMeshVertData> Data;
	TArray<FClothBufferIndexMapping> Sections;
	for (const FSkelMeshRenderSection& Section : Render.RenderSections)
	{
		auto& Mapping = Sections.AddZeroed_GetRef();
		if (Section.HasClothingData())
		{
			Mapping.MappingOffset = Data.Num();
			Mapping.BaseVertexIndex = Section.BaseVertexIndex;
			Mapping.LODBiasStride = Section.ClothMappingDataLODs[0].Num();
			for (const auto& Mappings : Section.ClothMappingDataLODs)
			{
				Data.Append(Mappings);
			}
		}
	}
	Render.ClothVertexBuffer.Init(Data, Sections);
	Ar << Render.ClothVertexBuffer;
}

struct FProfileEntry
{
	FSkinWeightInfo Row{};
	uint32 Offset = MAX_uint32;
};

bool WriteProfiles(FSource& Source, FArchive& Ar, FLevel& Level, bool bStreamed)
{
	auto& Render = Level.Render;
	const auto& Skin = Render.SkinWeightVertexBuffer;
	int32 Count = 0;
	if (!Source.Count(Count, 128, 5) || (Count && Skin.GetVariableBonesPerVertex()))
	{
		// This UE revision applies overrides using constant vertex strides.
		return false;
	}
	Ar << Count;
	TSet<FName> Used;
	for (int32 ProfileIndex = 0; ProfileIndex < Count; ++ProfileIndex)
	{
		FName Name;
		if (!Source.Name(Name) || Used.Contains(Name) || !Source.Available(int64(Skin.GetNumVertices()) * 5))
		{
			return false;
		}
		Used.Add(Name);
		TArray<uint8> Bones, Weights;
		// The profile uses the authored width, not the padded GPU vertex stride.
		uint8 Stride = static_cast<uint8>(Level.MaxInfluences);
		TMap<uint32, uint32> Offsets;
		// Bound the row lookup independently of input size. A collision only
		// evicts a reuse candidate and never aliases two different weights.
		TArray<FProfileEntry> Recent;
		Recent.SetNum(FMath::Min(Level.Weights.Num(), 4096));
		uint32 NumRows = 0;
		for (const auto& Section : Render.RenderSections)
		{
			for (uint32 Index = 0; Index < Section.NumVertices; ++Index)
			{
				FSkinWeightInfo Row{};
				if (!ReadWeights(Source, Section, Skin.Use16BitBoneWeight(), Row))
				{
					return false;
				}
				const uint32 Vertex = Section.BaseVertexIndex + Index;
				if (FMemory::Memcmp(&Row, &Level.Weights[Vertex], sizeof(Row)) == 0)
				{
					continue;
				}
				FProfileEntry& Entry = Recent[FCrc::MemCrc32(&Row, sizeof(Row)) % Recent.Num()];
				if (Entry.Offset != MAX_uint32 && FMemory::Memcmp(&Row, &Entry.Row, sizeof(Row)) == 0)
				{
					Offsets.Add(Vertex, Entry.Offset);
					continue;
				}
				Entry.Row = Row;
				Entry.Offset = NumRows++;
				Offsets.Add(Vertex, Entry.Offset);
				for (int32 I = 0; I < Stride; ++I)
				{
					Bones.Add(static_cast<uint8>(Row.InfluenceBones[I]));
					if (Skin.Use16BitBoneIndex())
					{
						Bones.Add(static_cast<uint8>(Row.InfluenceBones[I] >> 8));
					}
					if (Skin.Use16BitBoneWeight())
					{
						Weights.Add(static_cast<uint8>(Row.InfluenceWeights[I]));
					}
					Weights.Add(static_cast<uint8>(Row.InfluenceWeights[I] >> 8));
				}
			}
		}
		Ar << Name << Bones << Weights << Stride << Offsets;
		if (Ar.IsError())
		{
			return false;
		}
		if (bStreamed)
		{
			// Keep only the profile descriptor for the resident availability record.
			auto& Data = Render.SkinWeightProfilesData.AddOverrideData(Name);
			Data.NumWeightsPerVertex = Stride;
			Data.b16BitBoneIndices = Skin.Use16BitBoneIndex();
		}
	}
	return true;
}

bool ReadAttributes(FSource& Source, FLevel& Level, int32 PlatformIndex)
{
	int32 Count = 0;
	if (!Source.Count(Count, 128, 15))
	{
		return false;
	}
	TSet<FName> Names;
	const int32 Vertices = Level.Weights.Num();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FName Name;
		if (!Source.Name(Name) || Names.Contains(Name))
		{
			return false;
		}
		Names.Add(Name);
		uint8 Mask = 0, Type = 0;
		int32 Components = 0;
		TArray<float> Values;
		Source << Mask << Type << Components;
		if (Type > uint8(ESkeletalMeshVertexAttributeDataType::NUInt8) || Components < 1 || Components > 4 ||
		    (Mask >> UE_ARRAY_COUNT(Platforms)) || !Source.Array(Values, Vertices * Components) ||
		    Values.Num() != Vertices * Components)
		{
			return false;
		}
		for (float Value : Values)
		{
			if (!FMath::IsFinite(Value) ||
			    (Type == uint8(ESkeletalMeshVertexAttributeDataType::HalfFloat) && FMath::Abs(Value) > 65504.f))
			{
				return false;
			}
		}
		if ((Mask & (1u << PlatformIndex)) &&
		    !Level.Render.VertexAttributeBuffers.AddAttribute(Name, ESkeletalMeshVertexAttributeDataType(Type),
		                                                      Vertices, Components, Values))
		{
			return false;
		}
	}
	return true;
}

bool WriteMorphs(FSource& Source, FArchive& Ar, const FHeader& Mesh, const FLod& Lod,
                 const FModPlatformProfile& Profile, FSkeletalMeshLODRenderData& Render)
{
	bool bGpu = Mesh.MorphCount > 0 && (Profile.FeatureLevel == TEXT("SM5") || Profile.FeatureLevel == TEXT("SM6"));
	Ar << bGpu;
	TArray<FMorphTargetLODModel> Morphs;
	TArray<const FMorphTargetLODModel*> Models;
	Morphs.SetNum(Mesh.MorphCount);
	int32 RemainingDeltas = 4 * MaxVertices;
	for (auto& Morph : Morphs)
	{
		int32 Count = 0;
		if (!Source.Count(Count, FMath::Min(Lod.Vertices, RemainingDeltas), 28))
		{
			return false;
		}
		RemainingDeltas -= Count;
		Morph.Vertices.SetNum(Count);
		int32 Previous = INDEX_NONE;
		for (auto& Delta : Morph.Vertices)
		{
			Source << Delta;
			if (Source.IsError() || Delta.PositionDelta.ContainsNaN() || Delta.TangentZDelta.ContainsNaN() ||
			    Delta.PositionDelta.GetAbsMax() > 1.e7f || Delta.TangentZDelta.GetAbsMax() > 2.01f ||
			    Delta.SourceIdx >= uint32(Lod.Vertices) || int32(Delta.SourceIdx) <= Previous)
			{
				return false;
			}
			Previous = Delta.SourceIdx;
		}
		Models.Add(&Morph);
	}
	if (bGpu)
	{
		auto& Buffer = Render.MorphTargetVertexInfoBuffers;
		Buffer.InitMorphResourcesStreaming(Render.RenderSections, Models, Lod.Vertices, Lod.MorphTolerance);
		Ar << Buffer;
	}
	return !Ar.IsError();
}

bool WriteEdges(FBufferWriter& Ar, const FLod& Lod, const FLevel& Level)
{
	if (!(Lod.Layout & HalfEdges))
	{
		Ar.Strip(1);
		return !Ar.IsError();
	}
	// UE's adjacency routine walks the incident-edge list for every vertex. Do not pass isolated
	// vertices or an adversarial fan with quadratic traversal cost to the native implementation.
	TArray<uint16> Valence;
	Valence.SetNumZeroed(Lod.Vertices);
	for (uint32 Index : Level.Indices)
	{
		if (++Valence[Index] > 256)
		{
			return false;
		}
	}
	if (Valence.Contains(0))
	{
		return false;
	}
	TResourceArray<int32> StartingEdges, Twins;
	SkeletalMeshHalfEdgeUtility::BuildHalfEdgeBuffers(Level.Render, StartingEdges, Twins);
	Ar.Strip();
	Ar << StartingEdges << Twins;
	return !Ar.IsError();
}

/// Write the native buffer sequence shared by both storage modes.
bool WriteBuffers(FSource& Source, FBufferWriter& Ar, const FHeader& Mesh, const FLod& Lod,
                  const FModPlatformProfile& Profile, FLevel& Level, bool bStreamed)
{
	auto& Render = Level.Render;
	Ar.Strip();
	Render.MultiSizeIndexContainer.Serialize(Ar, true);
	Render.StaticVertexBuffers.PositionVertexBuffer.Serialize(Ar, true);
	Render.StaticVertexBuffers.StaticMeshVertexBuffer.Serialize(Ar, true);
	Ar << Render.SkinWeightVertexBuffer;
	if (Mesh.HasColors)
	{
		Render.StaticVertexBuffers.ColorVertexBuffer.Serialize(Ar, true);
	}
	if (Level.ClothEntries)
	{
		WriteCloth(Ar, Render);
	}
	if (Ar.IsError() || !WriteProfiles(Source, Ar, Level, bStreamed))
	{
		return false;
	}
	// Empty offline geometry defers BLAS creation to the native renderer on capable hardware.
	Ar << Render.SourceRayTracingGeometry.RawDataHeader;
	Render.SourceRayTracingGeometry.RawData.BulkSerialize(Ar);
	const FString Platform = Profile.Platform == TEXT("Win64") ? TEXT("Windows") : Profile.Platform;
	const int32 Bit = MakeArrayView(Platforms).IndexOfByPredicate(
	    [&Platform](const TCHAR* Value) { return Platform.Equals(Value, ESearchCase::CaseSensitive); });
	if (Ar.IsError() || Bit == INDEX_NONE || !ReadAttributes(Source, Level, Bit) ||
	    !WriteMorphs(Source, Ar, Mesh, Lod, Profile, Render))
	{
		return false;
	}
	Ar << Render.VertexAttributeBuffers;
	return !Ar.IsError() && WriteEdges(Ar, Lod, Level);
}

bool WriteLod(FSource& Source, FOutput& Ar, const FHeader& Mesh, const FLod& Lod, const FModPlatformProfile& Profile,
              FLevel& Level, bool bInline)
{
	auto& Render = Level.Render;
	bool bCookedOut = false;
	Ar.Strip();
	Ar << bCookedOut << bInline << Render.RequiredBones << Render.RenderSections << Render.ActiveBoneIndices;
	if (Ar.IsError())
	{
		return false;
	}
	auto Encode = [&](FBufferWriter& Writer)
	{
		if (!WriteBuffers(Source, Writer, Mesh, Lod, Profile, Level, !bInline))
		{
			return false;
		}
		// Only the render data is needed while appending the encoded payload.
		Level.Weights.Empty();
		Level.Indices.Empty();
		Level.Colors.Empty();
		return true;
	};
	if (!bInline)
	{
		return Ar.WriteExternalLod(Encode) && WriteAvailability(Ar, Render) && !Ar.IsError();
	}
	uint32 Size = 0;
	const int64 SizePosition = Ar.Tell();
	Ar << Size;
	const int64 Start = Ar.Tell();
	if (Ar.IsError() || !Encode(Ar))
	{
		return false;
	}
	const int64 End = Ar.Tell();
	Size = static_cast<uint32>(End - Start);
	Ar.Seek(SizePosition);
	Ar << Size;
	Ar.Seek(End);
	return !Ar.IsError();
}

bool BuildRenderData(FSource& Source, FOutput& Ar, uint32 SlotVersion, const FModPlatformProfile& Profile,
                     FString& Error)
{
	FHeader Header;
	FStreaming Streaming;
	const bool bStreamable = SlotVersion == StreamableVersion;
	if (!Header.Serialize(Source) || (bStreamable && !Streaming.Serialize(Source, Header)) ||
	    !Source.Available(Header.BoneCount * sizeof(int32)))
	{
		Error = TEXT("Invalid skeletal mesh input header.");
		return false;
	}
	const int32 Streamed = bStreamable ? StreamedLodCount(Header, Streaming, Profile) : 0;
	if (Streamed < 0 || Streamed >= Header.LodCount)
	{
		Error = TEXT("Invalid skeletal mesh streamed LOD count.");
		return false;
	}
	TArray<int32> Parents;
	Parents.SetNum(Header.BoneCount);
	for (int32 Index = 0; Index < Parents.Num(); ++Index)
	{
		int32& Parent = Parents[Index];
		Source << Parent;
		if (Index == 0 ? Parent != INDEX_NONE : Parent < 0 || Parent >= Index)
		{
			Error = TEXT("Invalid reference skeleton hierarchy.");
			return false;
		}
	}
	if (Profile.bKeepSkeletalMobileMinLOD)
	{
		Ar << Header.MobileBias;
	}
	Ar << Header.LodCount;
	for (int32 Index = 0; Index < Header.LodCount; ++Index)
	{
		FLod Lod;
		FLevel Level;
		if (!Lod.Serialize(Source) || !ReadBones(Source, Level, Parents) ||
		    !ReadGeometry(Source, Header, Lod, Profile, Level))
		{
			Error =
			    FString::Printf(TEXT("Invalid skeletal mesh geometry or unsupported bone palette at LOD %d."), Index);
			return false;
		}
		if (!WriteLod(Source, Ar, Header, Lod, Profile, Level, Index >= Streamed))
		{
			Error = FString::Printf(TEXT("Failed to encode skeletal mesh buffers or metadata at LOD %d."), Index);
			return false;
		}
	}
	if (!StaticMeshBuilder::BuildNanite(Source, Ar, Profile, Error))
	{
		return false;
	}
	uint8 InlinedLODs = static_cast<uint8>(Header.LodCount - Streamed);
	uint8 NonOptionalLODs = static_cast<uint8>(Header.LodCount);
	Ar << InlinedLODs << NonOptionalLODs;
	return !Ar.IsError() && !Source.IsError() && Source.AtEnd();
}
} // namespace SkinBuilder

bool BuildSkeletalMesh(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                       FString& Error)
{
	if (!Slot.Kind.Equals(TEXT("SkeletalMesh"), ESearchCase::CaseSensitive) ||
	    (Slot.Version != SkeletalMeshIR::Version && Slot.Version != SkeletalMeshIR::StreamableVersion) ||
	    !Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty() || Slot.Input.Num() > SkeletalMeshIR::MaxBytes)
	{
		Error = TEXT("Unexpected skeletal mesh resource kind, size, version or dependency.");
		return false;
	}
	SkinBuilder::FSource Source(MakeArrayView(Slot.Input));
	FResourceArtifact Result;
	SkinBuilder::FOutput Native(Result);
	if (!SkinBuilder::BuildRenderData(Source, Native, Slot.Version, Profile, Error))
	{
		if (Error.IsEmpty())
		{
			Error = TEXT("The skeletal mesh resource is oversized or has trailing bytes.");
		}
		return false;
	}
	Out = MoveTemp(Result);
	return true;
}
} // namespace ModContent
