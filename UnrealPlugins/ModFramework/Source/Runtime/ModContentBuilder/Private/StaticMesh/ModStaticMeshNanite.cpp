// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshNanite.cpp
 * @brief Rebuilds resident and streamed pages for the UE 5.6 Nanite
 * transcoder.
 * @details Static and skinned meshes share the same hierarchy and
 * install-fixup protocol.
 */
#include "ModStaticMeshResources.h"

#include "ModNaniteFormat.h"
#include "Rendering/NaniteResources.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent::StaticMeshBuilder
{
namespace Hierarchy
{
using namespace NaniteIR;

/** @brief CPU-side descriptors with logical references, independent of the
 * resident page pool.
 */
struct FGraph
{
	ModContent::NaniteIR::FInfo Info;
	TArray<uint32> Roots;
	TArray<FChild> Children;
	TArray<FPage> Pages;
};

static bool ReadNodes(FArchive& Ar, FGraph& Graph)
{
	ModContent::NaniteIR::FInfo& Info = Graph.Info;
	int32 Count = 0;
	Ar << Count;
	if (Ar.IsError() || Count < 1 || Count > Info.NodeCount ||
	    int64(Count) * 4 + int64(Info.NodeCount) * Fanout > Ar.TotalSize() - Ar.Tell())
	{
		return false;
	}
	Graph.Roots.SetNumZeroed(Count);
	for (int32 Id = 0; Id < Count; ++Id)
	{
		uint32& Index = Graph.Roots[Id];
		Ar << Index;
		if (Ar.IsError() || Index >= uint32(Info.NodeCount) || (Id ? Index <= Graph.Roots[Id - 1] : Index != 0))
		{
			return false;
		}
	}

	// Internal child indices are relative to the current hierarchy root and ordered parent first.
	// Check unique ownership and maximum depth without recursively walking untrusted links.
	TArray<uint8> Depth;
	Depth.Init(MAX_uint8, Info.NodeCount);
	Graph.Children.Reserve(Info.NodeCount * Fanout);
	for (int32 Id = 0; Id < Count; ++Id)
	{
		const uint32 Start = Graph.Roots[Id];
		const uint32 End = Id + 1 < Count ? Graph.Roots[Id + 1] : uint32(Info.NodeCount);
		Depth[Start] = 0;
		for (uint32 Node = Start; Node < End; ++Node)
		{
			if (Depth[Node] > NANITE_MAX_CLUSTER_HIERARCHY_DEPTH)
			{
				return false;
			}
			bool bUsed = false;
			for (uint32 Lane = 0; Lane < Fanout; ++Lane)
			{
				FChild& Child = Graph.Children.AddDefaulted_GetRef();
				if (!Child.Serialize(Ar, Info))
				{
					return false;
				}
				bUsed |= Child.Kind != EChild::Empty;
				if (Child.Kind == EChild::Node)
				{
					const uint32 Target = Start + Child.Index;
					if (Target <= Node || Target >= End || Depth[Target] != MAX_uint8)
					{
						return false;
					}
					Depth[Target] = Depth[Node] + 1;
				}
			}
			if (!bUsed)
			{
				return false;
			}
		}
	}
	return true;
}

// Disk packets hold the GPU transcoder's input, separate from the hierarchy and resource offset tables.
// Read fixed-width words without depending on the alignment of individual compressed pages.
static uint32 ReadWord(TConstArrayView<uint8> Bytes, uint32 Offset)
{
	uint32 Word = 0;
	FMemory::Memcpy(&Word, Bytes.GetData() + Offset, sizeof(Word));
	return Word;
}

static bool ValidPacket(const FPage& Page, bool bResident)
{
	const TConstArrayView<uint8> Bytes(Page.Attributes);
	const uint32 Size = Bytes.Num();
	const uint32 Count = Page.Clusters;
	const uint32 ClusterTable = 24;
	const uint32 TableStride = 36;
	const uint32 RawStart = ClusterTable + Count * TableStride;
	const uint32 GpuLimit = bResident ? NANITE_ROOT_PAGE_GPU_SIZE : NANITE_STREAMING_PAGE_GPU_SIZE;
	const uint32 Metadata = 16 + Count * sizeof(Nanite::FPackedCluster);
	if (Size < RawStart + Metadata || ReadWord(Bytes, 0) != Count || (ReadWord(Bytes, RawStart) & 65535) != Count)
	{
		return false;
	}
	const uint64 RawSize = uint64(ReadWord(Bytes, 4)) * 16;
	const uint32 Refs = ReadWord(Bytes, 8);
	const uint32 Decode = ReadWord(Bytes, 12);
	const uint32 StripMasks = ReadWord(Bytes, 16);
	const uint32 VertexMasks = ReadWord(Bytes, 20);
	if (RawSize < Metadata || RawSize > GpuLimit || RawStart + RawSize > Size || Decode < RawStart + Metadata ||
	    Decode > RawStart + RawSize || StripMasks < RawStart + RawSize || StripMasks > VertexMasks ||
	    VertexMasks > Size || Refs > Count * NANITE_MAX_CLUSTER_VERTICES)
	{
		return false;
	}
	const uint32 RefStart = VertexMasks + Count * (NANITE_MAX_CLUSTER_VERTICES / 8);
	if (RefStart + 2 * Refs > Size)
	{
		return false;
	}
	uint32 RefCount = 0;
	for (uint32 Id = 0; Id < Count; ++Id)
	{
		const uint32 Table = ClusterTable + Id * TableStride;
		const uint32 Indices = ReadWord(Bytes, Table);
		const uint32 Map = ReadWord(Bytes, Table + 4);
		const uint32 Vertices = ReadWord(Bytes, Table + 8);
		const uint32 Low = ReadWord(Bytes, Table + 12);
		const uint32 Mid = ReadWord(Bytes, Table + 16);
		const uint32 High = ReadWord(Bytes, Table + 20);
		const uint32 LocalRefs = ReadWord(Bytes, Table + 24);
		const uint32 Cluster = RawStart + 16 + Id * 16;
		const uint32 PositionInfo = ReadWord(Bytes, Cluster);
		const uint32 IndexInfo = ReadWord(Bytes, Cluster + 4);
		const uint32 VertexCount = PositionInfo & 0x3fff;
		if (Indices < RawStart + RawSize || Indices > StripMasks || Map < StripMasks || Map > VertexMasks ||
		    Vertices != RefStart + RefCount || LocalRefs > VertexCount || VertexCount > NANITE_MAX_CLUSTER_VERTICES ||
		    (IndexInfo & 255) > NANITE_MAX_CLUSTER_TRIANGLES || (PositionInfo >> 14) > GpuLimit ||
		    (IndexInfo >> 8) > GpuLimit || Low < RefStart + 2 * Refs || Low > Mid || Mid > High || High > Size)
		{
			return false;
		}
		RefCount += LocalRefs;
	}
	return RefCount == Refs;
}

static bool ValidateLinks(const FGraph& Graph)
{
	TBitArray<> Bound(false, Graph.Children.Num());
	for (int32 Id = 0; Id < Graph.Pages.Num(); ++Id)
	{
		const FPage& Page = Graph.Pages[Id];
		// The transcoder addresses external clusters by position in this ordered dependency list.
		// Each dependency must lead to a previously constructed parent, preventing recursive residency loops.
		TSet<uint32> Required;
		for (const FFixup& Parent : Page.Parents)
		{
			if (Parent.Cluster >= Graph.Pages[Parent.Page].Clusters)
			{
				return false;
			}
			if (Parent.Page != uint32(Id))
			{
				Required.Add(Parent.Page);
			}
		}
		for (uint32 Other : Page.Dependencies)
		{
			if (Other >= uint32(Id) || !Required.Remove(Other))
			{
				return false;
			}
		}
		if (!Required.IsEmpty())
		{
			return false;
		}
		for (const FFixup& Group : Page.Groups)
		{
			const uint32 Lane = Group.Node * Fanout + Group.Lane;
			const FChild& Child = Graph.Children[Lane];
			if (Child.Kind != EChild::Group || Group.Cluster + Child.Count > Graph.Pages[Group.Page].Clusters ||
			    Child.Index != Group.First || Child.Pages != Group.Count ||
			    (Group.Count == 0 && Group.Page >= Graph.Info.ResidentPages))
			{
				return false;
			}
			Bound[Lane] = true;
		}
	}
	for (int32 Id = 0; Id < Graph.Children.Num(); ++Id)
	{
		if (Graph.Children[Id].Kind == EChild::Group && !Bound[Id])
		{
			return false;
		}
	}
	return true;
}

static bool ReadGraph(FArchive& Ar, FGraph& Graph)
{
	if (!Graph.Info.Serialize(Ar) || !ReadNodes(Ar, Graph) ||
	    int64(Graph.Info.PageCount) * 20 > Ar.TotalSize() - Ar.Tell())
	{
		return false;
	}
	uint32 Clusters = 0;
	Graph.Pages.Reserve(Graph.Info.PageCount);
	for (int32 Id = 0; Id < Graph.Info.PageCount; ++Id)
	{
		FPage& Page = Graph.Pages.AddDefaulted_GetRef();
		if (!Page.Serialize(Ar, Graph.Info, Id) || !ValidPacket(Page, uint32(Id) < Graph.Info.ResidentPages))
		{
			return false;
		}
		Clusters += Page.Clusters;
	}
	return Clusters == Graph.Info.Clusters && ValidateLinks(Graph);
}

/** @brief Describes a native packet after its bulk position and dependency
 * slice are assigned.
 */
struct FPlacement
{
	uint32 Offset = 0;
	uint32 Length = 0;
	uint32 Dependencies = 0;
};

static FPlacement Place(FPage& Page, TArray<uint8>& Storage, TArray<uint32>& Dependencies)
{
	FPlacement Result;
	Result.Offset = Storage.Num();
	Result.Dependencies = Dependencies.Num();
	Dependencies.Append(Page.Dependencies);
	FMemoryWriter Writer(Storage, true, true);
	uint16 Magic = NANITE_FIXUP_MAGIC;
	uint16 Groups = static_cast<uint16>(Page.Groups.Num());
	uint16 Parents = static_cast<uint16>(Page.Parents.Num());
	Writer << Magic << Page.Clusters << Groups << Parents;
	for (FFixup& Fixup : Page.Groups)
	{
		uint32 Node = (Fixup.Node << 6) | Fixup.Lane;
		uint32 Range = (Fixup.First << 5) | Fixup.Count;
		Writer << Fixup.Page << Node << Fixup.Cluster << Range;
	}
	for (FFixup& Fixup : Page.Parents)
	{
		uint32 Position = (Fixup.Page << 8) | Fixup.Cluster;
		uint32 Range = (Fixup.First << 5) | Fixup.Count;
		Writer << Position << Range;
	}
	Storage.Append(Page.Attributes);
	Result.Length = Storage.Num() - Result.Offset;
	return Result;
}

static void WriteGraph(FArchive& Ar, FGraph& Graph)
{
	TArray<uint8> Resident, Streamable;
	TArray<uint32> Dependencies;
	TArray<FPlacement> Positions;
	ModContent::NaniteIR::FInfo& Info = Graph.Info;
	Positions.Reserve(Info.PageCount);
	for (int32 Id = 0; Id < Info.PageCount; ++Id)
	{
		TArray<uint8>& Storage = uint32(Id) < Info.ResidentPages ? Resident : Streamable;
		Positions.Add(Place(Graph.Pages[Id], Storage, Dependencies));
	}
	// Never carry the editor's cache-backed flag into a cooked game.
	uint32 Flags = 0;
	Ar << Flags;
	WriteInlineBytes(Ar, Streamable);
	Ar << Resident << Info.PageCount;
	for (int32 Id = 0; Id < Info.PageCount; ++Id)
	{
		FPlacement& Entry = Positions[Id];
		FPage& Page = Graph.Pages[Id];
		uint32 Size = Page.Attributes.Num();
		uint16 Count = static_cast<uint16>(Page.Dependencies.Num());
		Ar << Entry.Offset << Entry.Length << Size << Entry.Dependencies << Count << Page.Depth << Page.Flags;
	}
	Ar << Info.NodeCount;
	for (FChild& Child : Graph.Children)
	{
		uint32 Next = Child.Kind == EChild::Node ? Child.Index : MAX_uint32;
		uint32 Packed = Child.Kind == EChild::Node ? MAX_uint32 : 0;
		if (Child.Kind == EChild::Group)
		{
			Packed = (Child.Index << 14) | (uint32(Child.Pages) << 9) | Child.Count;
		}
		Ar << Child.Sphere << Child.Center << Child.Errors << Child.Extent << Next << Packed;
	}
	int32 NoAssemblies = 0, NoImposters = 0;
	Ar << Graph.Roots << Dependencies << NoAssemblies << Info.Bounds << NoImposters;
	Ar << Info.ResidentPages << Info.PositionPrecision << Info.NormalPrecision;
	Ar << Info.InputTriangles << Info.InputVertices << Info.Clusters;
}
} // namespace Hierarchy

bool BuildNanite(FArchive& Source, FArchive& Native, const FModPlatformProfile& Profile, FString& Error)
{
	uint8 Present = 0;
	Source << Present;
	Hierarchy::FGraph Graph;
	if (Source.IsError() || Present > 1 || (Present && !Hierarchy::ReadGraph(Source, Graph)))
	{
		Error = TEXT("Invalid Nanite hierarchy, cluster packet, page dependency or install fixup.");
		return false;
	}
	const bool bEnabled = Present && Profile.bNanite;
	WriteStripFlags(Native, 0, bEnabled);
	if (bEnabled)
	{
		Hierarchy::WriteGraph(Native, Graph);
	}
	if (Native.IsError())
	{
		Error = TEXT("Nanite resource exceeds the native mesh budget.");
		return false;
	}
	return true;
}
} // namespace ModContent::StaticMeshBuilder
