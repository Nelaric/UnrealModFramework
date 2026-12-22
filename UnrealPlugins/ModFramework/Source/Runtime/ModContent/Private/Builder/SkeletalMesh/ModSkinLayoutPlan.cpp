// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkinLayoutPlan.cpp
 * @brief Fits skeletal draw ranges to the target bone limit.
 * @details A draw must support every skin weight profile. Only a vertex
 * used by multiple draws needs copies in the output vertex stream.
 */
#include "ModSkinLayout.h"

#include "Algo/Sort.h"

namespace ModContent::SkinLayout
{
/// Partition one validated LOD without changing its triangle order.
namespace Planning
{
using namespace SkeletalMeshIR;

/// Owns the provisional layout and reuses lookup tables across draws.
class FPlanner
{
public:
	FPlanner(const FSourceLod& InLod, int32 InLimit, TFunctionRef<bool()> InCancelled, FString& InError)
	    : Lod(InLod), Limit(InLimit), IsCancelled(InCancelled), Error(InError)
	{
	}

	bool Build(FLayout& Out)
	{
		if (Limit <= 0)
		{
			Error = TEXT("The target has no usable skeletal bone palette.");
			return false;
		}

		FRemap& Remap = Layout.Remap;
		Remap.OriginalVertices = Lod.Record.Vertices;
		Remap.OriginalSections = Lod.Sections.Num();
		Remap.SourceVertices.Reserve(Remap.OriginalVertices);
		Remap.Parts.Reserve(Remap.OriginalSections);
		// ReadLod bounds the input by MaxIndices. Each triangle is
		// emitted exactly once, even when some vertices need copies.
		Layout.Indices.Reserve(Lod.Indices.Num());
		for (int32 Index = 0; Index < Lod.Sections.Num(); ++Index)
		{
			if (Cancelled() || !StartPart(Index))
			{
				return false;
			}
			const FSourceSection& Section = Lod.Sections[Index];
			if (Section.Bones.Num() <= Limit)
			{
				if (!KeepSection(Section))
				{
					return false;
				}
			}
			else if (!Partition(Section))
			{
				return false;
			}
		}
		Out = MoveTemp(Layout);
		return true;
	}

private:
	const FSourceLod& Lod;
	const int32 Limit;
	TFunctionRef<bool()> IsCancelled;
	FString& Error;
	FLayout Layout;

	// A vertex belongs to the current part if its last destination is
	// at or beyond FirstVertex. INDEX_NONE also identifies isolated vertices.
	TArray<int32> Destinations;
	// One-based part numbers avoid clearing the source palette per draw.
	TArray<int32> BoneParts;
	int64 WeightBytes = 0;

	bool Cancelled()
	{
		if (!IsCancelled())
		{
			return false;
		}
		Error = TEXT("Skeletal mesh layout cancelled.");
		return true;
	}

	bool StartPart(int32 Section)
	{
		FRemap& Remap = Layout.Remap;
		if (Remap.Parts.Num() >= MaxSections)
		{
			Error = TEXT("Bone palette splitting exceeds the skeletal section limit.");
			return false;
		}
		FPart& Part = Remap.Parts.AddDefaulted_GetRef();
		Part.SourceSection = Section;
		Part.FirstVertex = Remap.SourceVertices.Num();
		Part.FirstIndex = Layout.Indices.Num();
		return true;
	}

	// Copies in earlier sections can shift this section as a whole.
	bool KeepSection(const FSourceSection& Section)
	{
		FPart& Part = Layout.Remap.Parts.Last();
		Part.Vertices = Section.Record.Vertices;
		Part.Triangles = static_cast<int32>(Section.Record.Triangles);
		if (Part.Vertices > MaxVertices - Part.FirstVertex)
		{
			Error = TEXT("Bone palette splitting exceeds the skeletal vertex limit.");
			return false;
		}
		Part.Palette.Reserve(Section.Bones.Num());
		for (int32 Bone = 0; Bone < Section.Bones.Num(); ++Bone)
		{
			Part.Palette.Add(static_cast<uint16>(Bone));
		}
		for (int32 Vertex = 0; Vertex < Part.Vertices; ++Vertex)
		{
			if ((Vertex & 16383) == 0 && Cancelled())
			{
				return false;
			}
			Layout.Remap.SourceVertices.Add(Section.FirstVertex + Vertex);
		}
		const uint32 Shift = static_cast<uint32>(Part.FirstVertex - Section.FirstVertex);
		for (int32 Index = 0; Index < Part.Triangles * 3; ++Index)
		{
			if ((Index & 16383) == 0 && Cancelled())
			{
				return false;
			}
			Layout.Indices.Add(Lod.Indices[Section.FirstIndex + Index] + Shift);
		}
		return true;
	}

	bool CollectRow(FBytes Row, int32& Bytes)
	{
		FPart& Part = Layout.Remap.Parts.Last();
		Bytes += Row.Num();
		for (int32 Influence = 0; Influence < Row[0]; ++Influence)
		{
			const uint16 Bone = LocalBone(Row, Influence);
			if (BoneParts[Bone] == Layout.Remap.Parts.Num())
			{
				continue;
			}
			if (Part.Palette.Num() == Limit)
			{
				return false;
			}
			Part.Palette.Add(Bone);
			BoneParts[Bone] = Layout.Remap.Parts.Num();
		}
		return true;
	}

	bool CollectVertex(int32 Vertex, int32& Bytes)
	{
		FReducedWeights Scratch;
		if (!CollectRow(Lod.Weights.Row(Vertex, Lod.Influences, Scratch), Bytes))
		{
			return false;
		}
		for (const FProfile& Profile : Lod.Profiles)
		{
			if (!CollectRow(Profile.Weights.Row(Vertex, Lod.Influences, Scratch), Bytes))
			{
				return false;
			}
		}
		return true;
	}

	// A triangle is indivisible. Roll back provisional palette entries
	// on overflow. Their stamps expire as soon as the next part starts.
	bool TryPalette(TConstArrayView<uint32> Batch, int32& Bytes)
	{
		FPart& Part = Layout.Remap.Parts.Last();
		const int32 Previous = Part.Palette.Num();
		Bytes = 0;
		for (int32 Corner = 0; Corner < Batch.Num(); ++Corner)
		{
			const uint32 Vertex = Batch[Corner];
			if (Destinations[Vertex] >= Part.FirstVertex || Batch.Left(Corner).Contains(Vertex))
			{
				continue;
			}
			if (!CollectVertex(static_cast<int32>(Vertex), Bytes))
			{
				Part.Palette.SetNum(Previous, EAllowShrinking::Yes);
				return false;
			}
		}
		return true;
	}

	// Restore source order within each new part. A palette that only
	// needed compaction therefore preserves all vertex and index IDs.
	bool FinishPart()
	{
		FPart& Part = Layout.Remap.Parts.Last();
		Part.Palette.Sort();
		TArray<int32>& Vertices = Layout.Remap.SourceVertices;
		Part.Vertices = Vertices.Num() - Part.FirstVertex;
		Algo::Sort(MakeArrayView(Vertices).Slice(Part.FirstVertex, Part.Vertices));
		for (int32 Index = Part.FirstVertex; Index < Vertices.Num(); ++Index)
		{
			Destinations[Vertices[Index]] = Index;
		}
		for (int32 Index = 0; Index < Part.Triangles * 3; ++Index)
		{
			if ((Index & 16383) == 0 && Cancelled())
			{
				return false;
			}
			const uint32 SourceVertex = Lod.Indices[Part.FirstIndex + Index];
			Layout.Indices.Add(static_cast<uint32>(Destinations[SourceVertex]));
		}
		return true;
	}

	bool Append(TConstArrayView<uint32> Batch)
	{
		int32 Bytes = 0;
		FRemap& Remap = Layout.Remap;
		if (!TryPalette(Batch, Bytes))
		{
			const int32 Section = Remap.Parts.Last().SourceSection;
			const bool bEmpty = Remap.Parts.Last().FirstVertex == Remap.SourceVertices.Num();
			if (!bEmpty && (!FinishPart() || !StartPart(Section)))
			{
				return false;
			}
			if (bEmpty || !TryPalette(Batch, Bytes))
			{
				Error = FString::Printf(
				    TEXT("Skeletal section %d needs more than %d bones for one %s across its weight profiles."),
				    Section, Limit, Batch.Num() == 3 ? TEXT("triangle") : TEXT("isolated vertex"));
				return false;
			}
		}

		// Bound expansion work even when repeated seam vertices carry
		// many profiles. The writer enforces the complete byte budget.
		WeightBytes += Bytes;
		if (WeightBytes > MaxBytes)
		{
			Error = TEXT("Split skeletal weights exceed the mesh byte limit.");
			return false;
		}
		FPart& Part = Remap.Parts.Last();
		for (uint32 Vertex : Batch)
		{
			if (Destinations[Vertex] < Part.FirstVertex)
			{
				if (Remap.SourceVertices.Num() == MaxVertices)
				{
					Error = TEXT("Bone palette splitting exceeds the skeletal vertex limit.");
					return false;
				}
				Destinations[Vertex] = Remap.SourceVertices.Add(static_cast<int32>(Vertex));
			}
		}
		Part.Triangles += Batch.Num() / 3;
		return true;
	}

	bool Partition(const FSourceSection& Section)
	{
		if (Destinations.IsEmpty())
		{
			Destinations.Init(INDEX_NONE, Lod.Record.Vertices);
		}
		if (BoneParts.Num() < Section.Bones.Num())
		{
			BoneParts.AddZeroed(Section.Bones.Num() - BoneParts.Num());
		}
		const auto Indices = MakeArrayView(Lod.Indices);
		for (int32 Triangle = 0; Triangle < static_cast<int32>(Section.Record.Triangles); ++Triangle)
		{
			if (((Triangle & 1023) == 0 && Cancelled()) || !Append(Indices.Slice(Section.FirstIndex + Triangle * 3, 3)))
			{
				return false;
			}
		}

		// Unreferenced rows still own deformation and vertex attributes.
		// Retain them even when a section has no triangles at all.
		for (int32 Local = 0; Local < Section.Record.Vertices; ++Local)
		{
			const uint32 Vertex = static_cast<uint32>(Section.FirstVertex + Local);
			if (((Local & 1023) == 0 && Cancelled()) ||
			    (Destinations[Vertex] == INDEX_NONE && !Append(MakeArrayView(&Vertex, 1))))
			{
				return false;
			}
		}
		return FinishPart();
	}
};
} // namespace Planning

bool PlanLod(const FSourceLod& Lod, int32 Limit, FLayout& Layout, TFunctionRef<bool()> IsCancelled, FString& Error)
{
	return Planning::FPlanner(Lod, Limit, IsCancelled, Error).Build(Layout);
}
} // namespace ModContent::SkinLayout
