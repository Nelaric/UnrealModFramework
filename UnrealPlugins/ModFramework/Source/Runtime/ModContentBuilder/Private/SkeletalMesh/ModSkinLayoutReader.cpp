// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkinLayoutReader.cpp
 * @brief Reads source LODs before fitting bone palettes to a device.
 * @details Checks the original indices and vertex rows before a split
 * can remove an invalid entry or copy it into several draw ranges.
 */
#include "ModSkinLayout.h"

#include "Animation/SkeletalMeshVertexAttribute.h"

namespace ModContent::SkinLayout
{
/// Bounded access to the packed version-one skeletal mesh stream.
namespace LayoutReader
{
using namespace SkeletalMeshIR;

/// Binds one archive to the original slot for checked, non-owning slices.
struct FInput
{
	FArchive& Ar;
	FBytes Bytes;

	int32 Position() const
	{
		return static_cast<int32>(Ar.Tell());
	}

	bool Available(int64 Size) const
	{
		return !Ar.IsError() && Size >= 0 && Size <= Bytes.Num() - Ar.Tell();
	}

	bool Count(int32& Length, int32 Limit, int32 Stride) const
	{
		Ar << Length;
		return Length >= 0 && Length <= Limit && Available(int64(Length) * Stride);
	}

	template <typename T> bool Array(TArray<T>& Values, int32 Limit) const
	{
		static_assert(PLATFORM_LITTLE_ENDIAN && std::is_integral_v<T>);
		int32 Length = 0;
		if (!Count(Length, Limit, sizeof(T)))
		{
			return false;
		}
		if (Length)
		{
			Values.SetNumUninitialized(Length);
			Ar.Serialize(Values.GetData(), int64(Length) * sizeof(T));
		}
		return !Ar.IsError();
	}

	// Count or Available has already established that the range fits.
	FBytes Take(int32 Size) const
	{
		const int32 Begin = Position();
		Ar.Seek(Begin + Size);
		return Bytes.Slice(Begin, Size);
	}

	FBytes Since(int32 Begin) const
	{
		return Bytes.Slice(Begin, Position() - Begin);
	}
};

// Offsets need not be naturally aligned, even in the first section.
template <typename T> T Load(FBytes Data, int32 Offset)
{
	T Value;
	FMemory::Memcpy(&Value, Data.GetData() + Offset, sizeof(Value));
	return Value;
}

bool ValidFloats(FBytes Data, int32 Offset, int32 Count, float Limit = TNumericLimits<float>::Max())
{
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float Value = Load<float>(Data, Offset + 4 * Index);
		if (!FMath::IsFinite(Value) || FMath::Abs(Value) > Limit)
		{
			return false;
		}
	}
	return true;
}

// The unchanged bone lists retain their hierarchy for the native
// builder. Validate all original palette entries against the active
// set, including entries that no output draw will reference.
bool ReadBoneLists(FInput Source, TBitArray<>& Active, FSourceLod& Lod)
{
	const int32 Start = Source.Position();
	TArray<uint16> Required;
	TArray<uint16> Used;
	if (!Source.Array(Required, Active.Num()) || Required.IsEmpty() || !Source.Array(Used, Required.Num()) ||
	    Used.IsEmpty())
	{
		return false;
	}
	TBitArray<> Present(false, Active.Num());
	int32 Previous = INDEX_NONE;
	for (int32 Bone : Required)
	{
		if (Bone <= Previous || !Present.IsValidIndex(Bone))
		{
			return false;
		}
		Present[Bone] = true;
		Previous = Bone;
	}
	for (int32 Bone : Used)
	{
		if (!Present.IsValidIndex(Bone) || !Present[Bone] || Active[Bone])
		{
			return false;
		}
		Active[Bone] = true;
	}
	Lod.BoneLists = Source.Since(Start);
	return true;
}

// Retain the original half-edge traversal limits even when splitting
// a high-valence vertex would hide its total number of incident edges.
bool ValidValences(const FSourceLod& Lod)
{
	if (!(Lod.Record.Layout & HalfEdges))
	{
		return true;
	}
	TArray<uint16> Valence;
	Valence.SetNumZeroed(Lod.Record.Vertices);
	for (uint32 Vertex : Lod.Indices)
	{
		if (++Valence[Vertex] > 256)
		{
			return false;
		}
	}
	return !Valence.Contains(0);
}

bool ReadOverlaps(FInput Source, int32 Vertices, int32& Remaining, FSourceLod& Lod)
{
	for (int32 Vertex = 0; Vertex < Vertices; ++Vertex)
	{
		int32 Count = 0;
		if (!Source.Count(Count, FMath::Min(Vertices, Remaining), 4))
		{
			return false;
		}
		Remaining -= Count;
		const FBytes Row = Source.Take(Count * 4);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const int32 Other = Load<int32>(Row, 4 * Index);
			if (Other < 0 || Other >= Vertices || Other == Vertex)
			{
				return false;
			}
		}
		Lod.Overlaps.Add(Row);
	}
	return true;
}

bool ReadCloth(FInput Source, int32& Remaining, FSourceSection& Section)
{
	int32 Levels = 0;
	if (!Source.Count(Levels, MaxLods, 4))
	{
		return false;
	}
	const int32 Vertices = Section.Record.Vertices;
	int32 Stride = 0;
	for (int32 Level = 0; Level < Levels; ++Level)
	{
		int32 Count = 0;
		if (!Source.Count(Count, Remaining, 60) || (Count && Count != Vertices && Count != 5 * Vertices) ||
		    (Level && Count != Stride))
		{
			return false;
		}
		Remaining -= Count;
		Stride = Count;
		const FBytes Mappings = Source.Take(Count * 60);
		// Each mapping stores three float4 vectors, four uint16 mesh indices and a weight.
		for (int32 Offset = 0; Offset < Mappings.Num(); Offset += 60)
		{
			if (!ValidFloats(Mappings, Offset, 12) || !FMath::IsFinite(Load<float>(Mappings, Offset + 56)))
			{
				return false;
			}
		}
		Section.Cloth.Add(Mappings);
	}
	return (Stride != 0) == Section.Record.ClothGuid.IsValid();
}

bool ReadWeights(FInput Source, const FSourceSection& Section, FWeightTable& Table)
{
	const int32 Offset = Source.Position();
	uint8 Count = 0;
	Source.Ar << Count;
	if (!Count || Count > Section.Record.Influences || !Source.Available(4 * Count))
	{
		return false;
	}
	const FBytes Pairs = Source.Take(4 * Count);
	uint32 Sum = 0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const uint16 Bone = Load<uint16>(Pairs, 4 * Index);
		const uint16 Weight = Load<uint16>(Pairs, 4 * Index + 2);
		if (!Weight || !Section.Bones.IsValidIndex(Bone))
		{
			return false;
		}
		Sum += Weight;
	}
	Table.Offsets.Add(Offset);
	return Sum == MAX_uint16;
}

bool ReadVertices(FInput Source, const FSourceSection& Section, const FHeader& Mesh, FSourceLod& Lod)
{
	const int32 Size = 48 + 8 * Lod.Record.Channels + 4 * Mesh.HasColors;
	const float UVLimit = (Lod.Record.Layout & FullUV) ? TNumericLimits<float>::Max() : 65504.f;
	for (int32 Vertex = 0; Vertex < Section.Record.Vertices; ++Vertex)
	{
		if (!Source.Available(Size + 5))
		{
			return false;
		}
		const FBytes Data = Source.Take(Size);
		if (!ValidFloats(Data, 0, 3) || !ValidFloats(Data, 12, 9, 1.01f) ||
		    !ValidFloats(Data, 48, 2 * Lod.Record.Channels, UVLimit) || !ReadWeights(Source, Section, Lod.Weights))
		{
			return false;
		}
		Lod.Vertices.Add(Data);
	}
	return true;
}

bool ReadSections(FInput Source, const FHeader& Mesh, const TBitArray<>& Active, FSourceLod& Lod)
{
	const FLod& Record = Lod.Record;
	if (!Source.Available(int64(Record.Vertices) * (57 + 8 * Record.Channels + 4 * Mesh.HasColors)))
	{
		return false;
	}
	Lod.Sections.Reserve(Record.Sections);
	Lod.Overlaps.Reserve(Record.Vertices);
	Lod.Vertices.Reserve(Record.Vertices);
	Lod.Weights.Bytes = Source.Bytes;
	Lod.Weights.Offsets.Reserve(Record.Vertices);
	int32 RemainingOverlaps = 8 * MaxVertices;
	int32 RemainingCloth = MaxVertices;
	int32 FirstIndex = 0;
	for (int32 Id = 0; Id < Record.Sections; ++Id)
	{
		FSourceSection& Section = Lod.Sections.AddDefaulted_GetRef();
		Section.FirstIndex = FirstIndex;
		Section.FirstVertex = Lod.Vertices.Num();
		FSection& Draw = Section.Record;
		if (!Draw.Serialize(Source.Ar, Mesh) || Draw.Vertices > Record.Vertices - Section.FirstVertex ||
		    Draw.Triangles > uint32(Lod.Indices.Num() - FirstIndex) / 3u)
		{
			return false;
		}
		const int32 End = FirstIndex + 3 * static_cast<int32>(Draw.Triangles);
		for (int32 Index = FirstIndex; Index < End; ++Index)
		{
			const uint32 Vertex = Lod.Indices[Index];
			if (Vertex < uint32(Section.FirstVertex) || Vertex >= uint32(Section.FirstVertex + Draw.Vertices))
			{
				return false;
			}
		}
		FirstIndex = End;
		if (!Source.Array(Section.Bones, Mesh.BoneCount) || Section.Bones.IsEmpty())
		{
			return false;
		}
		for (int32 Bone : Section.Bones)
		{
			if (!Active.IsValidIndex(Bone) || !Active[Bone])
			{
				return false;
			}
		}
		if (!ReadOverlaps(Source, Draw.Vertices, RemainingOverlaps, Lod) ||
		    !ReadCloth(Source, RemainingCloth, Section) || !ReadVertices(Source, Section, Mesh, Lod))
		{
			return false;
		}
	}
	return Lod.Vertices.Num() == Record.Vertices && FirstIndex == Lod.Indices.Num() && ValidValences(Lod);
}

bool ReadName(FInput Source, TSet<FName>& Names)
{
	int32 Length = 0;
	if (!Source.Count(Length, NAME_SIZE - 1, 1) || !Length)
	{
		return false;
	}
	ANSICHAR Text[NAME_SIZE];
	Source.Ar.Serialize(Text, Length);
	if (Source.Ar.IsError())
	{
		return false;
	}
	const FUTF8ToTCHAR Decoded(Text, Length);
	const FString NameText(Decoded.Length(), Decoded.Get());
	const FTCHARToUTF8 RoundTrip(*NameText);
	if (RoundTrip.Length() != Length || FMemory::Memcmp(RoundTrip.Get(), Text, Length) != 0 ||
	    !FName::IsValidXName(NameText, INVALID_NAME_CHARACTERS))
	{
		return false;
	}
	const FName Name(*NameText);
	if (Name.IsNone() || Names.Contains(Name))
	{
		return false;
	}
	Names.Add(Name);
	return true;
}

bool ReadProfiles(FInput Source, FSourceLod& Lod)
{
	int32 Count = 0;
	// At least one byte in each name and one influence per vertex.
	if (!Source.Count(Count, 128, 5 + 5 * Lod.Record.Vertices))
	{
		return false;
	}
	TSet<FName> Names;
	Lod.Profiles.SetNum(Count);
	for (FProfile& Profile : Lod.Profiles)
	{
		const int32 Start = Source.Position();
		if (!ReadName(Source, Names) || !Source.Available(int64(Lod.Record.Vertices) * 5))
		{
			return false;
		}
		Profile.Name = Source.Since(Start);
		Profile.Weights.Bytes = Source.Bytes;
		Profile.Weights.Offsets.Reserve(Lod.Record.Vertices);
		for (const FSourceSection& Section : Lod.Sections)
		{
			for (int32 Vertex = 0; Vertex < Section.Record.Vertices; ++Vertex)
			{
				if (!ReadWeights(Source, Section, Profile.Weights))
				{
					return false;
				}
			}
		}
	}
	return true;
}

bool ReadAttributes(FInput Source, FSourceLod& Lod)
{
	int32 Count = 0;
	if (!Source.Count(Count, 128, 15 + 4 * Lod.Record.Vertices))
	{
		return false;
	}
	TSet<FName> Names;
	Lod.Attributes.SetNum(Count);
	for (FAttribute& Attribute : Lod.Attributes)
	{
		const int32 Start = Source.Position();
		if (!ReadName(Source, Names))
		{
			return false;
		}
		uint8 Mask = 0;
		uint8 Type = 0;
		Source.Ar << Mask << Type << Attribute.Components;
		if (Source.Ar.IsError() || (Mask >> UE_ARRAY_COUNT(Platforms)) ||
		    Type > uint8(ESkeletalMeshVertexAttributeDataType::NUInt8) || Attribute.Components < 1 ||
		    Attribute.Components > 4)
		{
			return false;
		}
		const int32 Expected = Lod.Record.Vertices * Attribute.Components;
		int32 Values = 0;
		if (!Source.Count(Values, Expected, 4) || Values != Expected)
		{
			return false;
		}
		Attribute.Header = Source.Since(Start);
		Attribute.Values = Source.Take(4 * Values);
		const bool bHalf = Type == uint8(ESkeletalMeshVertexAttributeDataType::HalfFloat);
		if (!ValidFloats(Attribute.Values, 0, Values, bHalf ? 65504.f : TNumericLimits<float>::Max()))
		{
			return false;
		}
	}
	return true;
}

bool ReadMorphs(FInput Source, const FHeader& Mesh, FSourceLod& Lod)
{
	if (!Source.Available(int64(Mesh.MorphCount) * 4))
	{
		return false;
	}
	Lod.Morphs.SetNum(Mesh.MorphCount);
	int32 Remaining = 4 * MaxVertices;
	for (FBytes& Deltas : Lod.Morphs)
	{
		int32 Count = 0;
		if (!Source.Count(Count, FMath::Min(Lod.Record.Vertices, Remaining), 28))
		{
			return false;
		}
		Remaining -= Count;
		Deltas = Source.Take(28 * Count);
		int32 Previous = INDEX_NONE;
		for (int32 Offset = 0; Offset < Deltas.Num(); Offset += 28)
		{
			const uint32 Vertex = Load<uint32>(Deltas, Offset + 24);
			if (Vertex >= uint32(Lod.Record.Vertices) || int32(Vertex) <= Previous ||
			    !ValidFloats(Deltas, Offset, 3, 1.e7f) || !ValidFloats(Deltas, Offset + 12, 3, 2.01f))
			{
				return false;
			}
			Previous = static_cast<int32>(Vertex);
		}
	}
	return true;
}
} // namespace LayoutReader

bool ReadLod(FArchive& Reader, FBytes Input, const SkeletalMeshIR::FHeader& Mesh, FSourceLod& Lod)
{
	if (Input.Num() > SkeletalMeshIR::MaxBytes || Reader.TotalSize() != Input.Num() || Reader.Tell() < 0 ||
	    Reader.Tell() >= Input.Num() || !Lod.Record.Serialize(Reader))
	{
		return false;
	}
	const LayoutReader::FInput Source{Reader, Input};
	TBitArray<> Active(false, Mesh.BoneCount);
	return LayoutReader::ReadBoneLists(Source, Active, Lod) && Source.Array(Lod.Indices, SkeletalMeshIR::MaxIndices) &&
	       !Lod.Indices.IsEmpty() && Source.Array(Lod.ImportMap, Lod.Record.Vertices) &&
	       (Lod.ImportMap.IsEmpty() || Lod.ImportMap.Num() == Lod.Record.Vertices) &&
	       LayoutReader::ReadSections(Source, Mesh, Active, Lod) && LayoutReader::ReadProfiles(Source, Lod) &&
	       LayoutReader::ReadAttributes(Source, Lod) && LayoutReader::ReadMorphs(Source, Mesh, Lod) &&
	       !Reader.IsError();
}
} // namespace ModContent::SkinLayout
