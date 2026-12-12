// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshNanite.cpp
 * @brief Decomposes precompiled Nanite data into hierarchy, dependency and transcode records.
 */
#include "ModStaticMeshNanite.h"

#include "ModNaniteFormat.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "Rendering/NaniteResources.h"
#include "Serialization/MemoryReader.h"
#include "StaticMeshResources.h"

namespace Mod::Editor::StaticMeshCompiler
{
namespace Hierarchy
{
using namespace ModContent::NaniteIR;

static bool GatherNodes(Nanite::FResources& Data, FArchive& Ar, const ModContent::NaniteIR::FInfo& Info)
{
	if (Data.HierarchyRootOffsets.IsEmpty() || Data.HierarchyRootOffsets.Num() > Info.NodeCount)
	{
		return false;
	}
	Ar << Data.HierarchyRootOffsets;
	for (const Nanite::FPackedHierarchyNode& Node : Data.HierarchyNodes)
	{
		for (uint32 Lane = 0; Lane < Fanout; ++Lane)
		{
			FChild Child;
			const uint32 Link = Node.Misc2[Lane].ResourcePageIndex_NumPages_GroupPartSize;
			if (Link)
			{
				Child.Sphere = Node.LODBounds[Lane];
				Child.Center = Node.Misc0[Lane].BoxBoundsCenter;
				Child.Errors = Node.Misc0[Lane].MinLODError_MaxParentLODError;
				Child.Extent = Node.Misc1[Lane].BoxBoundsExtent;
				if (Link == MAX_uint32)
				{
					Child.Kind = EChild::Node;
					Child.Index = Node.Misc1[Lane].ChildStartReference;
				}
				else
				{
					// A live editor may already have patched the leaf's ChildStartReference to a GPU page.
					// The linker must recreate it from the logical page fixups instead.
					Child.Kind = EChild::Group;
					Child.Index = Link >> 14;
					Child.Pages = (Link >> 9) & 31;
					Child.Count = Link & 511;
				}
			}
			if (!Child.Serialize(Ar, Info))
			{
				return false;
			}
		}
	}
	return !Ar.IsError() && Ar.Tell() <= ModContent::StaticMeshIR::MaxBytes;
}

static bool DecodeFixups(FMemoryReaderView& Reader, FPage& Page)
{
	uint16 Magic = 0, Groups = 0, Parents = 0;
	Reader << Magic << Page.Clusters << Groups << Parents;
	if (Reader.IsError() || Magic != NANITE_FIXUP_MAGIC || Reader.TotalSize() != 8 + Groups * 16 + Parents * 8)
	{
		return false;
	}
	Page.Groups.Reserve(Groups);
	for (int32 Id = 0; Id < Groups; ++Id)
	{
		FFixup& Group = Page.Groups.AddDefaulted_GetRef();
		uint32 NodeAndLane = 0, PageRange = 0;
		Reader << Group.Page << NodeAndLane << Group.Cluster << PageRange;
		Group.Node = NodeAndLane >> 6;
		Group.Lane = NodeAndLane & 63;
		Group.First = PageRange >> 5;
		Group.Count = PageRange & 31;
	}
	Page.Parents.Reserve(Parents);
	for (int32 Id = 0; Id < Parents; ++Id)
	{
		FFixup& Parent = Page.Parents.AddDefaulted_GetRef();
		uint32 Location = 0, PageRange = 0;
		Reader << Location << PageRange;
		Parent.Page = Location >> 8;
		Parent.Cluster = Location & 255;
		Parent.First = PageRange >> 5;
		Parent.Count = PageRange & 31;
	}
	return !Reader.IsError() && Reader.AtEnd();
}

static bool GatherPages(const Nanite::FResources& Data, TConstArrayView<uint8> Streamed,
                        const ModContent::NaniteIR::FInfo& Info, FArchive& Ar)
{
	for (int32 Id = 0; Id < Info.PageCount; ++Id)
	{
		const Nanite::FPageStreamingState& Page = Data.PageStreamingStates[Id];
		const TConstArrayView<uint8> Storage =
		    uint32(Id) < Info.ResidentPages ? MakeArrayView(Data.RootData) : Streamed;
		if (Page.BulkSize <= Page.PageSize || Page.PageSize > PageLimit ||
		    uint64(Page.BulkOffset) + Page.BulkSize > uint32(Storage.Num()) ||
		    uint64(Page.DependenciesStart) + Page.DependenciesNum > uint32(Data.PageDependencies.Num()))
		{
			return false;
		}
		const int32 FixupSize = static_cast<int32>(Page.BulkSize - Page.PageSize);
		FMemoryReaderView Table(Storage.Slice(Page.BulkOffset, FixupSize), true);
		FPage Record;
		if (!DecodeFixups(Table, Record))
		{
			return false;
		}
		Record.Depth = Page.MaxHierarchyDepth;
		Record.Flags = Page.Flags;
		if (Page.DependenciesNum)
		{
			Record.Dependencies.Append(Data.PageDependencies.GetData() + Page.DependenciesStart, Page.DependenciesNum);
		}
		Record.Attributes.Append(Storage.GetData() + Page.BulkOffset + FixupSize, Page.PageSize);
		if (!Record.Serialize(Ar, Info, Id))
		{
			return false;
		}
	}
	return true;
}

static bool Capture(UObject& Owner, Nanite::FResources& Data, FArchive& Ar)
{
	static_assert(NANITE_MAX_BVH_NODE_FANOUT == Fanout && NANITE_MAX_CLUSTERS_PER_PAGE_BITS == 8);
	static_assert(NANITE_MAX_HIERACHY_CHILDREN_BITS == 6 && NANITE_MAX_GROUP_PARTS_BITS == 5);
	if (!Data.AssemblyTransforms.IsEmpty() || !Data.ImposterAtlas.IsEmpty() ||
	    (Data.ResourceFlags & ~uint32(NANITE_RESOURCE_FLAG_STREAMING_DATA_IN_DDC)) != 0)
	{
		return false;
	}
	ModContent::NaniteIR::FInfo Info;
	Info.Bounds = Data.MeshBounds;
	Info.Clusters = Data.NumClusters;
	Info.InputTriangles = Data.NumInputTriangles;
	Info.InputVertices = Data.NumInputVertices;
	Info.PositionPrecision = Data.PositionPrecision;
	Info.NormalPrecision = Data.NormalPrecision;
	Info.ResidentPages = Data.NumRootPages;
	Info.PageCount = Data.PageStreamingStates.Num();
	Info.NodeCount = Data.HierarchyNodes.Num();
	uint8 Present = 1;
	Ar << Present;
	if (!Info.Serialize(Ar) || !GatherNodes(Data, Ar, Info))
	{
		return false;
	}
	if (!Data.HasStreamingData())
	{
		return GatherPages(Data, {}, Info, Ar);
	}
	// A partially resident editor asset can have only the key for its remaining compressed clusters.
	// Resolve these now. Neither a DDC address nor a reference to the local author machine enters L1.
	const bool bResolve =
	    !Data.StreamablePages.IsBulkDataLoaded() && (Data.ResourceFlags & NANITE_RESOURCE_FLAG_STREAMING_DATA_IN_DDC);
	if (bResolve)
	{
		if (Data.DDCKeyHash.IsZero() || Data.DDCRawHash.IsZero())
		{
			return false;
		}
		// The public API both starts the read and finalizes it when ready.
		// Keep the migrated package alive throughout the bounded wait.
		bool bFailed = false;
		const double EndTime = FPlatformTime::Seconds() + 60.0;
		while (!Data.RebuildBulkDataFromCacheAsync(&Owner, bFailed))
		{
			if (FPlatformTime::Seconds() >= EndTime)
			{
				return false;
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
		if (bFailed || Data.HasBuildFromDDCError())
		{
			return false;
		}
	}
	ON_SCOPE_EXIT
	{
		if (bResolve)
		{
			Data.DropBulkData();
		}
	};
	const int64 Size = Data.StreamablePages.GetBulkDataSize();
	if (Size <= 0 || Size > ModContent::StaticMeshIR::MaxBytes - Ar.Tell())
	{
		return false;
	}
	const uint8* Bytes = static_cast<const uint8*>(Data.StreamablePages.LockReadOnly());
	ON_SCOPE_EXIT
	{
		Data.StreamablePages.Unlock();
	};
	return Bytes && GatherPages(Data, MakeArrayView(Bytes, static_cast<int32>(Size)), Info, Ar);
}
} // namespace Hierarchy

bool GatherNaniteHierarchy(UObject& Owner, Nanite::FResources& Data, FArchive& Ar, FString& Error)
{
	if (!Hierarchy::Capture(Owner, Data, Ar))
	{
		Error = TEXT("The Nanite hierarchy has unresolved clusters, unsupported page features or invalid references.");
		return false;
	}
	return true;
}

bool GatherMeshNanite(UStaticMesh& Mesh, FStaticMeshRenderData& Data, FArchive& Ar, FString& Error)
{
	if (!Data.HasValidNaniteData())
	{
		if (Mesh.NaniteSettings.bEnabled)
		{
			Error = TEXT("No portable Nanite hierarchy was available for the enabled mesh.");
			return false;
		}
		uint8 Present = 0;
		Ar << Present;
		return !Ar.IsError();
	}
	if (!Data.bHasNaniteFallbackMesh)
	{
		Error = TEXT("The Nanite mesh has no fallback geometry for non-Nanite renderers.");
		return false;
	}
	return GatherNaniteHierarchy(Mesh, *Data.NaniteResourcesPtr.Get(), Ar, Error);
}
} // namespace Mod::Editor::StaticMeshCompiler
