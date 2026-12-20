// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkinLayoutGeometry.cpp
 * @brief Rebuilds LOD streams after fitting sections to the device.
 * @details The reader owns input validation. Geometry and deformation use
 * the same output vertex order, including every copy at a section boundary.
 */
#include "ModSkinLayout.h"

#include "Algo/BinarySearch.h"

namespace ModContent::SkinLayout
{
namespace GeometryWriter
{
/// V1 stores three barycentric vectors, four source indices and one weight.
constexpr int32 ClothMappingBytes = 60;

/// One bounded write pass over the planned sections and their vertex streams.
class FLodWriter
{
public:
	FLodWriter(FArchive& InWriter, const FSourceLod& InLod, const FLayout& Layout, TFunctionRef<bool()> InCancelled)
	    : Writer(InWriter), Lod(InLod), Remap(Layout.Remap), IsCancelled(InCancelled)
	{
	}

	bool Write(const SkeletalMeshIR::FHeader& Mesh, const TArray<uint32>& Indices)
	{
		SkeletalMeshIR::FLod Record = Lod.Record;
		Record.Vertices = Remap.SourceVertices.Num();
		Record.Sections = Remap.Parts.Num();
		if (IsCancelled() || !Record.Serialize(Writer))
		{
			return false;
		}

		Copy(Lod.BoneLists);
		int32 IndexCount = Indices.Num();
		Writer << IndexCount;
		Writer.Serialize(const_cast<uint32*>(Indices.GetData()), int64(IndexCount) * sizeof(uint32));
		if (!WriteImportMap())
		{
			return false;
		}

		Destinations.Init(INDEX_NONE, Lod.Record.Vertices);
		for (const FPart& Part : Remap.Parts)
		{
			const FSourceSection& Section = Lod.Sections[Part.SourceSection];
			if (IsCancelled() || !WriteSection(Mesh, Section, Part) || !WriteOverlaps(Section, Part) ||
			    !WriteCloth(Section, Part) || !WriteVertices(Part, Lod.Weights, /*bGeometry=*/true))
			{
				return false;
			}
		}
		return WriteProfiles() && WriteAttributes();
	}

private:
	void Copy(FBytes Bytes)
	{
		Writer.Serialize(const_cast<uint8*>(Bytes.GetData()), Bytes.Num());
	}

	// Import indices, cloth mappings and attributes have fixed-size rows.
	// Batch consecutive source vertices without crossing a seam or a gap.
	bool WriteRows(FBytes Bytes, int32 Stride, int32 SourceBase, TConstArrayView<int32> Vertices)
	{
		int32 First = 0;
		while (First < Vertices.Num())
		{
			if (IsCancelled() || Writer.IsError())
			{
				return false;
			}
			const int32 BatchEnd = FMath::Min(First + 4096, Vertices.Num());
			while (First < BatchEnd)
			{
				int32 End = First + 1;
				while (End < BatchEnd && Vertices[End] == Vertices[End - 1] + 1)
				{
					++End;
				}
				Copy(Bytes.Slice((Vertices[First] - SourceBase) * Stride, (End - First) * Stride));
				First = End;
			}
		}
		return !Writer.IsError();
	}

	bool WriteImportMap()
	{
		int32 Count = Lod.ImportMap.IsEmpty() ? 0 : Remap.SourceVertices.Num();
		Writer << Count;
		if (!Count)
		{
			return !Writer.IsError();
		}
		const FBytes Bytes(reinterpret_cast<const uint8*>(Lod.ImportMap.GetData()),
		                   Lod.ImportMap.Num() * int32(sizeof(int32)));
		return WriteRows(Bytes, sizeof(int32), 0, Remap.SourceVertices);
	}

	bool WriteSection(const SkeletalMeshIR::FHeader& Mesh, const FSourceSection& Section, const FPart& Part)
	{
		SkeletalMeshIR::FSection Record = Section.Record;
		Record.Vertices = Part.Vertices;
		Record.Triangles = Part.Triangles;
		if (!Record.Serialize(Writer, Mesh))
		{
			return false;
		}

		int32 Count = Part.Palette.Num();
		Writer << Count;
		for (uint16 Ordinal : Part.Palette)
		{
			uint16 Bone = Section.Bones[Ordinal];
			Writer << Bone;
		}
		return !Writer.IsError();
	}

	// The inverse map contains absolute output indices. Parts are written
	// consecutively, so stale entries always precede the current part.
	bool WriteOverlaps(const FSourceSection& Section, const FPart& Part)
	{
		const int32 End = Part.FirstVertex + Part.Vertices;
		for (int32 Vertex = Part.FirstVertex; Vertex < End; ++Vertex)
		{
			Destinations[Remap.SourceVertices[Vertex]] = Vertex;
		}
		for (int32 Vertex = Part.FirstVertex; Vertex < End; ++Vertex)
		{
			if (Writer.IsError() || ((Vertex & 4095) == 0 && IsCancelled()))
			{
				return false;
			}

			const FBytes Row = Lod.Overlaps[Remap.SourceVertices[Vertex]];
			if (Row.Num() > RemainingScanBytes)
			{
				return false;
			}
			RemainingScanBytes -= Row.Num();
			Neighbors.Reset();
			for (int32 Offset = 0; Offset < Row.Num(); Offset += int32(sizeof(int32)))
			{
				if (Offset && (Offset & 65535) == 0 && IsCancelled())
				{
					return false;
				}
				int32 Local;
				FMemory::Memcpy(&Local, Row.GetData() + Offset, sizeof(Local));
				const int32 Other = Destinations[Section.FirstVertex + Local];
				if (Other >= Part.FirstVertex)
				{
					if (Neighbors.Num() >= Part.Vertices || RemainingOverlaps == 0)
					{
						return false;
					}
					--RemainingOverlaps;
					Neighbors.Add(Other - Part.FirstVertex);
				}
			}
			Writer << Neighbors;
		}
		return !Writer.IsError();
	}

	bool WriteCloth(const FSourceSection& Section, const FPart& Part)
	{
		int32 Levels = Section.Cloth.Num();
		Writer << Levels;
		const auto Vertices = MakeArrayView(Remap.SourceVertices).Slice(Part.FirstVertex, Part.Vertices);
		for (FBytes Mappings : Section.Cloth)
		{
			// The reader established a uniform stride of zero, one or five
			// mappings per vertex. Their indices refer to the simulation mesh.
			const int32 PerVertex = Mappings.Num() / ClothMappingBytes / Section.Record.Vertices;
			int32 Count = PerVertex * Part.Vertices;
			if (Count > RemainingCloth)
			{
				return false;
			}
			RemainingCloth -= Count;
			Writer << Count;
			if (Count && !WriteRows(Mappings, PerVertex * ClothMappingBytes, Section.FirstVertex, Vertices))
			{
				return false;
			}
		}
		return !Writer.IsError();
	}

	// The planned palette is strictly increasing. Look up only the bones
	// actually used by this row to keep profile work proportional to weights.
	bool WriteWeights(const FPart& Part, FBytes Row)
	{
		if (Part.Palette.Num() == Lod.Sections[Part.SourceSection].Bones.Num())
		{
			Copy(Row);
			return !Writer.IsError();
		}

		// This row already fits the target. Remap only its bone indices
		// to preserve both weight precision and accumulation order.
		uint8 Packed[1 + 4 * FInfluencePolicy::Maximum];
		if (Row.Num() > int32(sizeof(Packed)))
		{
			return false;
		}
		FMemory::Memcpy(Packed, Row.GetData(), Row.Num());
		for (int32 Influence = 0; Influence < Row[0]; ++Influence)
		{
			const uint16 Bone = LocalBone(Row, Influence);
			const int32 Local = Algo::LowerBound(Part.Palette, Bone);
			if (!Part.Palette.IsValidIndex(Local) || Part.Palette[Local] != Bone)
			{
				return false;
			}
			const uint16 Ordinal = static_cast<uint16>(Local);
			FMemory::Memcpy(Packed + 1 + 4 * Influence, &Ordinal, sizeof(Ordinal));
		}
		Writer.Serialize(Packed, Row.Num());
		return !Writer.IsError();
	}

	bool WriteVertices(const FPart& Part, const FWeightTable& Weights, bool bGeometry)
	{
		const int32 End = Part.FirstVertex + Part.Vertices;
		for (int32 Index = Part.FirstVertex; Index < End; ++Index)
		{
			if ((Index & 4095) == 0 && IsCancelled())
			{
				return false;
			}
			const int32 Source = Remap.SourceVertices[Index];
			if (bGeometry)
			{
				Copy(Lod.Vertices[Source]);
			}
			FReducedWeights Scratch;
			if (!WriteWeights(Part, Weights.Row(Source, Lod.Influences, Scratch)))
			{
				return false;
			}
		}
		return true;
	}

	bool WriteProfiles()
	{
		int32 Count = Lod.Profiles.Num();
		Writer << Count;
		for (const FProfile& Profile : Lod.Profiles)
		{
			Copy(Profile.Name);
			for (const FPart& Part : Remap.Parts)
			{
				if (!WriteVertices(Part, Profile.Weights, /*bGeometry=*/false))
				{
					return false;
				}
			}
		}
		return !Writer.IsError();
	}

	bool WriteAttributes()
	{
		int32 Count = Lod.Attributes.Num();
		Writer << Count;
		for (const FAttribute& Attribute : Lod.Attributes)
		{
			// Only the trailing float count changes in an attribute header.
			Copy(Attribute.Header.Slice(0, Attribute.Header.Num() - int32(sizeof(int32))));
			int32 Values = Remap.SourceVertices.Num() * Attribute.Components;
			Writer << Values;
			if (!WriteRows(Attribute.Values, Attribute.Components * int32(sizeof(float)), 0, Remap.SourceVertices))
			{
				return false;
			}
		}
		return !Writer.IsError();
	}

	FArchive& Writer;
	const FSourceLod& Lod;
	const FRemap& Remap;
	TFunctionRef<bool()> IsCancelled;
	TArray<int32> Destinations;
	TArray<int32> Neighbors;
	// A high-valence vertex can appear in many parts even if few of its
	// neighbors follow it. Cap the repeated scans independently of output.
	int32 RemainingScanBytes = SkeletalMeshIR::MaxBytes;
	int32 RemainingOverlaps = 8 * SkeletalMeshIR::MaxVertices;
	int32 RemainingCloth = SkeletalMeshIR::MaxVertices;
};
} // namespace GeometryWriter

bool WriteGeometry(FArchive& Writer, const SkeletalMeshIR::FHeader& Mesh, const FSourceLod& Lod, const FLayout& Layout,
                   TFunctionRef<bool()> IsCancelled)
{
	GeometryWriter::FLodWriter Geometry(Writer, Lod, Layout, IsCancelled);
	return Geometry.Write(Mesh, Layout.Indices);
}
} // namespace ModContent::SkinLayout
