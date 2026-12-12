// Copyright (c) 2026 Nelaric Contributors
/** @file ModNaniteFormat.h
 * @brief Relocatable cluster hierarchy and page references shared by static
 * and skinned mesh compilers.
 * @details Leaf addresses are symbolic. A render process's resident page
 * addresses are never transferable.
 */
#pragma once

#include "ModStaticMeshFormat.h"

/** @brief Portable version of the UE 5.6 Nanite transcode stream. The target
 * packs nodes and resolves bulk positions.
 */
namespace ModContent::NaniteIR
{
/// One hierarchy node consists of four potential children.
inline constexpr uint32 Fanout = 4;
/// Bounds on 16-bit page and node identities.
inline constexpr int32 MaxRecords = 65536;
/// Upper bound for one compressed page, excluding fixups.
inline constexpr int32 PageLimit = 192 * 1024;

/** @brief Aggregate cluster counts, bounds and precision, independent of how
 * the game allocates pages.
 */
struct FInfo
{
	/// Original local-space bounding volume.
	FBoxSphereBounds3f Bounds{ForceInit};
	/// Number of source triangles before clustering.
	uint32 InputTriangles = 0;
	/// Number of source vertex records.
	uint32 InputVertices = 0;
	/// Number of addressable clusters.
	uint32 Clusters = 0;
	/// Signed base-two position quantization factor.
	int32 PositionPrecision = 0;
	/// Number of bits per normal component.
	int32 NormalPrecision = 0;
	/// Number of root pages resident at initialization.
	uint32 ResidentPages = 0;
	/// Count of all root and streamable pages.
	int32 PageCount = 0;
	/// Count of four-child hierarchy nodes.
	int32 NodeCount = 0;

	/** @brief Transfers and bounds a complete hierarchy header.
	 * @param Ar Portable mesh stream.
	 * @return False for an impossible count, malformed bounds or invalid
	 * quantization.
	 */
	bool Serialize(FArchive& Ar)
	{
		Ar << Bounds << InputTriangles << InputVertices << Clusters << PositionPrecision << NormalPrecision;
		Ar << ResidentPages << PageCount << NodeCount;
		return !Ar.IsError() && !Bounds.ContainsNaN() && Bounds.BoxExtent.GetMin() >= 0 && Bounds.SphereRadius >= 0 &&
		       InputVertices && InputTriangles && Clusters && PositionPrecision >= -20 && PositionPrecision <= 43 &&
		       NormalPrecision >= 0 && NormalPrecision <= 15 && PageCount > 0 && PageCount <= MaxRecords &&
		       ResidentPages > 0 && ResidentPages <= uint32(PageCount) && Clusters <= uint32(PageCount) * 256 &&
		       NodeCount > 0 && NodeCount <= MaxRecords;
	}
};

/// Child role and its associated symbols.
enum class EChild : uint8
{
	/// Unused branch.
	Empty,
	/// Reference to a lower hierarchy level.
	Node,
	/// Cluster group addressed by its page dependencies.
	Group
};

/// Spatial and error metrics for one visible subtree.
struct FChild
{
	/// Discriminates interior nodes and terminal cluster groups.
	EChild Kind = EChild::Empty;
	/// LOD sphere center and radius.
	FVector4f Sphere{0, 0, 0, 0};
	/// Box midpoint.
	FVector3f Center{};
	/// Box half-size.
	FVector3f Extent{};
	/// Lower and upper LOD error encoded as two IEEE half scalars.
	uint32 Errors = 0;
	/// Next node for a branch, or first required non-resident page for a leaf.
	uint32 Index = 0;
	/// Number of pages required by a leaf.
	uint8 Pages = 0;
	/// Number of clusters addressed by the leaf.
	uint16 Count = 0;

	/** @brief Transfers the metrics and typed target of one subtree.
	 * @param Ar Portable input or output.
	 * @param Info Validated hierarchy header.
	 * @return False for invalid geometry or out-of-bounds references.
	 */
	bool Serialize(FArchive& Ar, const FInfo& Info)
	{
		uint8 Tag = static_cast<uint8>(Kind);
		Ar << Tag;
		Kind = static_cast<EChild>(Tag);
		if (Kind == EChild::Empty || Ar.IsError())
		{
			return !Ar.IsError();
		}
		Ar << Sphere << Center << Extent << Errors << Index;
		if (Ar.IsError() || Sphere.ContainsNaN() || Center.ContainsNaN() || Extent.ContainsNaN() ||
		    Extent.GetMin() < 0 || Sphere.W < 0)
		{
			return false;
		}
		if (Kind == EChild::Node)
		{
			return Index < uint32(Info.NodeCount);
		}
		Ar << Pages << Count;
		return !Ar.IsError() && Kind == EChild::Group && Count > 0 && Count <= 256 && Pages <= 31 &&
		       (Pages == 0 ? Index == 0
		                   : Index >= Info.ResidentPages && uint64(Index) + Pages <= uint32(Info.PageCount));
	}
};

/** @brief Install-time reference to a cluster or a leaf group. Dependencies
 * use logical page indices.
 */
struct FFixup
{
	/// Target page.
	uint32 Page = 0;
	/// First cluster in the target page.
	uint32 Cluster = 0;
	/// First page required before installing this reference.
	uint32 First = 0;
	/// Number of nonresident dependencies.
	uint8 Count = 0;
	/// Target hierarchy node for group fixups only.
	uint32 Node = 0;
	/// Target hierarchy lane for group fixups only.
	uint8 Lane = 0;

	/** @brief Transfers a page fixup and checks its immediate index domains.
	 * @param Ar Resource stream.
	 * @param Info Parent hierarchy.
	 * @param bGroup Whether the fixup targets a hierarchy child.
	 * @return False if the encoded destination is outside its domain.
	 */
	bool Serialize(FArchive& Ar, const FInfo& Info, bool bGroup)
	{
		Ar << Page << Cluster << First << Count;
		if (bGroup)
		{
			Ar << Node << Lane;
		}
		return !Ar.IsError() && Page < uint32(Info.PageCount) && Cluster < 256 && Count <= 31 &&
		       (Count == 0 ? First == 0
		                   : First >= Info.ResidentPages && uint64(First) + Count <= uint32(Info.PageCount)) &&
		       (!bGroup || (Node < uint32(Info.NodeCount) && Lane < Fanout));
	}
};

/** @brief One transcode packet. Dependencies, fixup lists and compressed
 * attributes have independent lengths.
 */
struct FPage
{
	/// Number of compressed clusters.
	uint16 Clusters = 0;
	/// Maximum traversal depth needed when installed.
	uint8 Depth = 0;
	/// Set for relative vertex references.
	uint8 Flags = 0;
	/// Ordered page symbols for relative decoding.
	TArray<uint32> Dependencies;
	/// Links to group hierarchy entries.
	TArray<FFixup> Groups;
	/// Links to parent clusters.
	TArray<FFixup> Parents;
	/// Platform-independent compressed geometry consumed by the Nanite transcoder.
	TArray<uint8> Attributes;

	/** @brief Transfers page tables and the shared transcode program input.
	 * @param Ar Portable resource archive.
	 * @param Info Parent hierarchy.
	 * @param Index Logical page being transferred.
	 * @return False for invalid lengths, dependencies, page limits or fixups.
	 */
	bool Serialize(FArchive& Ar, const FInfo& Info, uint32 Index)
	{
		int32 GroupCount = Groups.Num(), ParentCount = Parents.Num(), DependencyCount = Dependencies.Num();
		Ar << Clusters << Depth << Flags << GroupCount << ParentCount << DependencyCount;
		const int64 Bytes = int64(GroupCount) * 18 + int64(ParentCount) * 13 + int64(DependencyCount) * 4;
		if (Ar.IsError() || !Clusters || Clusters > (Index < Info.ResidentPages ? 64 : 256) || Depth > 14 ||
		    Flags > 1 || GroupCount <= 0 || GroupCount > MAX_uint16 || ParentCount < 0 || ParentCount > MAX_uint16 ||
		    DependencyCount < 0 || DependencyCount > ParentCount ||
		    Bytes > (Ar.IsLoading() ? Ar.TotalSize() : StaticMeshIR::MaxBytes) - Ar.Tell())
		{
			return false;
		}
		if (Ar.IsLoading())
		{
			Groups.SetNum(GroupCount);
			Parents.SetNum(ParentCount);
			Dependencies.SetNumZeroed(DependencyCount);
		}
		for (uint32& Id : Dependencies)
		{
			Ar << Id;
			if (Id >= uint32(Info.PageCount) || Id == Index)
			{
				return false;
			}
		}
		for (FFixup& Group : Groups)
		{
			if (!Group.Serialize(Ar, Info, true))
			{
				return false;
			}
		}
		for (FFixup& Parent : Parents)
		{
			if (!Parent.Serialize(Ar, Info, false))
			{
				return false;
			}
		}
		return StaticMeshIR::TransferBytes(Ar, Attributes, PageLimit);
	}
};
} // namespace ModContent::NaniteIR
