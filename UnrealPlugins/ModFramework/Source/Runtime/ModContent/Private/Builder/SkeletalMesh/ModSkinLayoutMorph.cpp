// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkinLayoutMorph.cpp
 * @brief Preserves CPU and GPU morph deltas when bone palettes split a draw.
 * @details An imported vertex can acquire several render indices. Both
 * streams must carry the same displacement at every copy of that vertex.
 */
#include "ModSkinLayout.h"

#include "Algo/BinarySearch.h"
#include "Animation/MorphTarget.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/ObjectMacros.h"

namespace ModContent::SkinLayout
{
/// Shared delta expansion and the native UMorphTarget export layout.
namespace Morph
{
/// Two float triples and one unsigned source index in the v1 stream.
constexpr int32 DeltaBytes = 28;

/// Index every copy once so sparse morphs visit only affected vertices.
struct FVertexCopies
{
	TArray<int32> First;
	TArray<int32> Next;
	int32 Remaining = 4 * SkeletalMeshIR::MaxVertices;

	bool Build(const FRemap& Remap)
	{
		if (Remap.SourceVertices.IsEmpty())
		{
			return Remap.Parts.IsEmpty();
		}
		if (Remap.Parts.IsEmpty() || Remap.OriginalVertices < 1 || Remap.OriginalVertices > SkeletalMeshIR::MaxVertices)
		{
			return false;
		}
		First.Init(INDEX_NONE, Remap.OriginalVertices);
		Next.SetNumUninitialized(Remap.SourceVertices.Num());
		for (int32 Vertex = Next.Num() - 1; Vertex >= 0; --Vertex)
		{
			const int32 Source = Remap.SourceVertices[Vertex];
			if (!First.IsValidIndex(Source))
			{
				return false;
			}
			Next[Vertex] = First[Source];
			First[Source] = Vertex;
		}
		return !First.Contains(INDEX_NONE);
	}

	// CPU exports contain a separate copy of the source deltas. Validate both
	// representations against the same bounds as the native mesh builder.
	bool Expand(FArchive& Reader, int32 Count, const FRemap& Remap, TFunctionRef<bool()> IsCancelled,
	            TArray<FMorphTargetDelta>& Out)
	{
		if (Reader.IsError() || Count < 0 || Count > Remap.OriginalVertices || Count > Remaining ||
		    int64(Count) * DeltaBytes > Reader.TotalSize() - Reader.Tell())
		{
			return false;
		}
		Out.Reset(Count);
		int32 Previous = INDEX_NONE;
		bool bOrdered = true;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FMorphTargetDelta Delta;
			Reader << Delta;
			if (Reader.IsError() || Delta.SourceIdx >= uint32(Remap.OriginalVertices) ||
			    int32(Delta.SourceIdx) <= Previous || Delta.PositionDelta.ContainsNaN() ||
			    Delta.TangentZDelta.ContainsNaN() || Delta.PositionDelta.GetAbsMax() > 1.e7f ||
			    Delta.TangentZDelta.GetAbsMax() > 2.01f || (!(Index & 4095) && IsCancelled()))
			{
				return false;
			}
			Previous = int32(Delta.SourceIdx);
			int32 Target = First.IsEmpty() ? Previous : First[Previous];
			while (Target != INDEX_NONE)
			{
				if (Out.Num() >= Remaining)
				{
					return false;
				}
				Delta.SourceIdx = uint32(Target);
				bOrdered = bOrdered && (Out.IsEmpty() || Out.Last().SourceIdx < Delta.SourceIdx);
				Out.Add(Delta);
				Target = Next.IsEmpty() ? INDEX_NONE : Next[Target];
			}
		}
		Remaining -= Out.Num();
		if (!bOrdered)
		{
			Out.Sort([](const FMorphTargetDelta& A, const FMorphTargetDelta& B) { return A.SourceIdx < B.SourceIdx; });
		}
		return true;
	}
};

// Only the native tail of a local mesh subobject can change. Its tagged
// properties, optional GUID and all relocation offsets remain in place.
bool ReadPrefix(FMemoryReader& Reader, const FPortableExport& Object, int32& Count)
{
	if (Object.ScriptEnd < 0 || Object.ScriptEnd > Object.Data.Num() ||
	    (!Object.Relocations.IsEmpty() && Object.Relocations.Last().Offset >= Object.ScriptEnd))
	{
		return false;
	}
	Reader.Seek(Object.ScriptEnd);
	uint32 HasGuid = 0;
	Reader << HasGuid;
	if (HasGuid == 1)
	{
		FGuid Guid;
		Reader << Guid;
		if (Reader.IsError() || !Guid.IsValid())
		{
			return false;
		}
	}
	uint8 Global = 0, ClassBits = 0;
	Reader << Global << ClassBits << Count;
	return !Reader.IsError() && HasGuid <= 1 && (Global == 1 || Global == 5) && !ClassBits && Count >= 0;
}

// A section that split into multiple draws may have deltas in only a subset.
// The sorted output lets us locate each affected draw once.
void FindSections(const FRemap& Remap, TConstArrayView<FMorphTargetDelta> Deltas, TArray<int32>& Sections)
{
	Sections.Reset();
	int32 End = 0;
	for (const auto& Delta : Deltas)
	{
		const int32 Vertex = int32(Delta.SourceIdx);
		if (Vertex >= End)
		{
			const int32 Index = Algo::UpperBoundBy(Remap.Parts, Vertex, &FPart::FirstVertex) - 1;
			const FPart& Part = Remap.Parts[Index];
			End = Part.FirstVertex + Part.Vertices;
			Sections.Add(Index);
		}
	}
}

/// Native CPU metadata following one serialized delta array.
struct FModel
{
	int32 BaseVertices = 0;
	TArray<int32> Sections;
	uint32 Generated = 0;
	int32 SourcePathLength = 0;

	bool Read(FArchive& Reader, const FRemap& Remap)
	{
		int32 Count = 0;
		Reader << BaseVertices << Count;
		if (Reader.IsError() || BaseVertices < 0 || BaseVertices > SkeletalMeshIR::MaxVertices || Count < 0 ||
		    Count > Remap.OriginalSections)
		{
			return false;
		}
		Sections.SetNumUninitialized(Count);
		for (int32& Section : Sections)
		{
			Reader << Section;
			if (Reader.IsError() || Section < 0 || Section >= Remap.OriginalSections)
			{
				return false;
			}
		}
		// The author writer always emits a four-byte bool and an empty source filename.
		Reader << Generated << SourcePathLength;
		return !Reader.IsError() && Generated <= 1 && SourcePathLength == 0;
	}

	void Update(const FRemap& Remap, TConstArrayView<FMorphTargetDelta> Deltas)
	{
		if (Remap.Parts.IsEmpty())
		{
			return;
		}
		if (BaseVertices || !Deltas.IsEmpty())
		{
			BaseVertices = Remap.SourceVertices.Num();
		}
		FindSections(Remap, Deltas, Sections);
	}
};

/// One retained inverse per LOD serves all CPU morph targets owned by a mesh.
struct FMesh
{
	TConstArrayView<FRemap> Lods;
	TArray<FVertexCopies> Copies;
	int64 BytesLeft = SkeletalMeshIR::MaxBytes;

	bool Rebuild(FPortableExport& Object, TArray<uint8>& Output, TFunctionRef<bool()> IsCancelled)
	{
		FMemoryReader Reader(Object.Data, true);
		int32 Count = 0;
		if (!ReadPrefix(Reader, Object, Count) || Count > Lods.Num() || Reader.Tell() > BytesLeft)
		{
			return false;
		}
		FMemoryWriter Writer(Output, true);
		Writer.Serialize(Object.Data.GetData(), Reader.Tell());
		TArray<FMorphTargetDelta> Deltas;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FRemap& Remap = Lods[Index];
			uint32 Stripped = 0;
			int32 DeltaCount = 0;
			Reader << Stripped << DeltaCount;
			FModel Model;
			if (Stripped || !Copies[Index].Expand(Reader, DeltaCount, Remap, IsCancelled, Deltas) ||
			    !Model.Read(Reader, Remap))
			{
				return false;
			}
			Model.Update(Remap, Deltas);
			// Six words frame the two arrays in each LOD model.
			if (Writer.Tell() + 24 + int64(Deltas.Num()) * DeltaBytes + 4 * Model.Sections.Num() > BytesLeft)
			{
				return false;
			}
			Writer << Stripped << Deltas << Model.BaseVertices << Model.Sections << Model.Generated
			       << Model.SourcePathLength;
		}
		BytesLeft -= Writer.Tell();
		return !Writer.IsError() && !Reader.IsError() && Reader.AtEnd();
	}
};

bool IsMorphTarget(const FPortablePackage& Package, const FPortableExport& Object)
{
	if (Object.Class >= 0 || (Object.ObjectFlags & (RF_ClassDefaultObject | RF_ArchetypeObject)))
	{
		return false;
	}
	const FPortableImport& Type = Package.Imports[-Object.Class - 1];
	return Type.ObjectName == TEXT("MorphTarget") && Type.Outer < 0 &&
	       Package.Imports[-Type.Outer - 1].ObjectName == TEXT("/Script/Engine");
}

/// Hold replacements until every CPU model has been decoded successfully.
struct FReplacement
{
	FPortableExport* Object;
	TArray<uint8> Bytes;
};
} // namespace Morph

bool WriteMorphs(FArchive& Writer, const FSourceLod& Lod, const FRemap& Remap, TFunctionRef<bool()> IsCancelled)
{
	Morph::FVertexCopies Copies;
	if (!Lod.Morphs.IsEmpty() && !Copies.Build(Remap))
	{
		return false;
	}
	TArray<FMorphTargetDelta> Deltas;
	for (FBytes Bytes : Lod.Morphs)
	{
		FMemoryReaderView Reader(Bytes, true);
		if (IsCancelled() || Bytes.Num() % Morph::DeltaBytes ||
		    !Copies.Expand(Reader, Bytes.Num() / Morph::DeltaBytes, Remap, IsCancelled, Deltas))
		{
			return false;
		}
		Writer << Deltas;
		if (Writer.IsError())
		{
			return false;
		}
	}
	return !Writer.IsError();
}

bool RemapMorphExports(FPortablePackage& Package, int32 Owner, TConstArrayView<FRemap> Lods,
                       TFunctionRef<bool()> IsCancelled, FString& Error)
{
	TArray<Morph::FReplacement> Pending;
	Morph::FMesh Mesh;
	Mesh.Lods = Lods;
	for (FPortableExport& Object : Package.Exports)
	{
		if (Object.Outer != Owner || !Morph::IsMorphTarget(Package, Object))
		{
			continue;
		}
		if (Pending.IsEmpty())
		{
			for (const FRemap& Remap : Lods)
			{
				if (IsCancelled() || !Mesh.Copies.AddDefaulted_GetRef().Build(Remap))
				{
					Error = TEXT("Cannot map skeletal mesh vertices for CPU morph targets.");
					return false;
				}
			}
		}
		Morph::FReplacement& Replacement = Pending.AddDefaulted_GetRef();
		Replacement.Object = &Object;
		if (IsCancelled() || !Mesh.Rebuild(Object, Replacement.Bytes, IsCancelled))
		{
			Error = TEXT("Cannot remap skeletal morph target ") + Object.ObjectName;
			return false;
		}
	}
	for (auto& Replacement : Pending)
	{
		Replacement.Object->Data = MoveTemp(Replacement.Bytes);
	}
	return true;
}
} // namespace ModContent::SkinLayout
