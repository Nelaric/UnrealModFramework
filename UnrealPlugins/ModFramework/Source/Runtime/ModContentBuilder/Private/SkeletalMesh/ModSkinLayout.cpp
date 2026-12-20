// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkinLayout.cpp
 * @brief Fits skeletal sections to the device before native buffer creation.
 * @details The original slot stays intact until all of its LODs have been
 * mapped. CPU morph exports and runtime material overrides follow the same
 * layout as the GPU streams.
 */
#include "ModSkinLayout.h"

#include "GPUSkinPublicDefs.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent::SkinLayout
{
static_assert(FInfluencePolicy::Minimum == MAX_INFLUENCES_PER_STREAM &&
              FInfluencePolicy::Fixed == EXTRA_BONE_INFLUENCES && FInfluencePolicy::Maximum == MAX_TOTAL_INFLUENCES);

namespace
{
/// Rewritten records are subject to the same bounds as the imported mesh.
class FLayoutWriter final : public FMemoryWriter
{
public:
	explicit FLayoutWriter(TArray<uint8>& Output) : FMemoryWriter(Output, true)
	{
	}

	void Serialize(void* Data, int64 Size) override
	{
		if (IsError() || Size < 0 || Size > SkeletalMeshIR::MaxBytes - Tell())
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Data, Size);
	}
};

/// Only copy the unmodified ranges once, even when only the last LOD changes.
struct FLayoutPass
{
	const FModPlatformProfile& Target;
	TFunctionRef<bool()> IsCancelled;
	TArray<FRemap> Lods;
	TArray<uint8> Output;
	int32 Copied = 0;
	bool bSplit = false;

	FLayoutPass(const FModPlatformProfile& InTarget, TFunctionRef<bool()> InCancelled)
	    : Target(InTarget), IsCancelled(InCancelled)
	{
	}

	FInfluencePolicy Limits(uint8 AssetLimit, bool bHasProfiles) const
	{
		return FInfluencePolicy::ForLod(AssetLimit, Target.DefaultBoneInfluenceLimit, Target.bUnlimitedBoneInfluences,
		                                Target.UnlimitedInfluencesThreshold, bHasProfiles);
	}

	// The native builder verifies every section against the declared
	// bound. Avoid indexing vertex and cloth streams when even a fixed
	// stride can hold all weights and no palette can require splitting.
	bool Fits(const SkeletalMeshIR::FHeader& Mesh, const SkeletalMeshIR::FMeshPolicy& Policy) const
	{
		if (Mesh.BoneCount > Target.MaxSkinBones)
		{
			return false;
		}
		for (int32 Index = 0; Index < Mesh.LodCount; ++Index)
		{
			if (Limits(Policy.Influences[Index], true).NeedsFit(Policy.Width[Index]))
			{
				return false;
			}
		}
		return true;
	}

	bool Rewrite(FBytes Input, const SkeletalMeshIR::FHeader& Mesh, const SkeletalMeshIR::FMeshPolicy& Policy,
	             FMemoryReaderView& Reader, FString& Error)
	{
		FLayoutWriter Writer(Output);
		Lods.SetNum(Mesh.LodCount);
		for (int32 Index = 0; Index < Mesh.LodCount; ++Index)
		{
			const int32 Start = static_cast<int32>(Reader.Tell());
			FSourceLod Lod;
			if (IsCancelled() || !ReadLod(Reader, Input, Mesh, Lod))
			{
				Error = FString::Printf(TEXT("Cannot read skeletal mesh sections at LOD %d."), Index);
				return false;
			}
			FRemap& Remap = Lods[Index];
			Remap.OriginalVertices = Lod.Record.Vertices;
			Remap.OriginalSections = Lod.Record.Sections;
			// Only project validated rows. Select the fixed stride for a
			// profile before counting bones for the triangle palette.
			Lod.Influences = Limits(Policy.Influences[Index], !Lod.Profiles.IsEmpty());
			if (!Lod.Influences.Limit)
			{
				Error = FString::Printf(TEXT("Skin weight profiles at LOD %d require a fixed vertex stride."), Index);
				return false;
			}
			bool bRewrite = false;
			for (FSourceSection& Section : Lod.Sections)
			{
				int32& Width = Section.Record.Influences;
				if (Width > Policy.Width[Index])
				{
					Error = FString::Printf(TEXT("Skeletal section exceeds its influence bound at LOD %d."), Index);
					return false;
				}
				bRewrite |= Section.Bones.Num() > Target.MaxSkinBones || Lod.Influences.NeedsFit(Width);
				Width = Lod.Influences.Retained(Width);
			}
			if (!bRewrite)
			{
				continue;
			}
			// The first copy retains the header, streaming limits and parents.
			Writer.Serialize(const_cast<uint8*>(Input.GetData()) + Copied, Start - Copied);
			FLayout Layout;
			if (!PlanLod(Lod, Target.MaxSkinBones, Layout, IsCancelled, Error) ||
			    !WriteGeometry(Writer, Mesh, Lod, Layout, IsCancelled) ||
			    !WriteMorphs(Writer, Lod, Layout.Remap, IsCancelled) || Writer.IsError())
			{
				if (Error.IsEmpty())
				{
					Error = FString::Printf(TEXT("Cannot remap skeletal mesh deformation at LOD %d."), Index);
				}
				return false;
			}
			if (Layout.Remap.Parts.Num() != Lod.Record.Sections)
			{
				bSplit = true;
				Remap = MoveTemp(Layout.Remap);
			}
			Copied = static_cast<int32>(Reader.Tell());
		}
		if (Copied)
		{
			// The independent Nanite hierarchy is validated by BuildNanite.
			Writer.Serialize(const_cast<uint8*>(Input.GetData()) + Copied, Input.Num() - Copied);
		}
		return !Writer.IsError() && !Reader.IsError() && !IsCancelled();
	}
};

bool FitSlot(FPortablePackage& Package, int32 Owner, FResourceSlot& Slot, FLayoutPass& Pass, FString& Error)
{
	FMemoryReaderView Reader(MakeArrayView(Slot.Input), true);
	SkeletalMeshIR::FHeader Header;
	SkeletalMeshIR::FMeshPolicy Policy;
	if (Slot.Input.Num() > SkeletalMeshIR::MaxBytes || !Header.Serialize(Reader) ||
	    !Policy.Serialize(Reader, Header, Slot.Version) || Pass.Target.MaxSkinBones <= 0 ||
	    Header.BoneCount * 4 > Reader.TotalSize() - Reader.Tell())
	{
		Error = TEXT("Invalid skeletal mesh descriptor or device bone limit.");
		return false;
	}
	if (Pass.Fits(Header, Policy))
	{
		return true;
	}
	// Even a small skeleton may exceed the per-vertex influence limit.
	Reader.Seek(Reader.Tell() + Header.BoneCount * 4);
	if (!Pass.Rewrite(Slot.Input, Header, Policy, Reader, Error))
	{
		return false;
	}
	if (Pass.bSplit)
	{
		TArray<TArray<int32>> Sections;
		for (const FRemap& Lod : Pass.Lods)
		{
			TArray<int32>& Map = Sections.AddDefaulted_GetRef();
			for (const FPart& Part : Lod.Parts)
			{
				Map.Add(Part.SourceSection);
			}
		}
		if (!SkeletalMeshIR::RemapMaterials(Package, Package.Exports[Owner - 1], Sections))
		{
			Error = TEXT("Invalid skeletal mesh LOD material overrides.");
			return false;
		}
		if (Header.MorphCount && !RemapMorphExports(Package, Owner, Pass.Lods, Pass.IsCancelled, Error))
		{
			return false;
		}
	}
	return true;
}
} // namespace

bool FitSkinLayout(FPortablePackage& Package, const FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled,
                   FString& Error)
{
	if (!Package.Resources.ContainsByPredicate([](const FResourceSlot& Slot)
	                                           { return Slot.Kind == TEXT("SkeletalMesh"); }))
	{
		return true;
	}

	int64 Remaining = MaxSectionSize;
	for (const FResourceSlot& Slot : Package.Resources)
	{
		Remaining -= Slot.Input.Num();
	}
	for (int32 Index = 0; Index < Package.Exports.Num(); ++Index)
	{
		FPortableExport& Object = Package.Exports[Index];
		for (const FRelocation& Fixup : Object.Relocations)
		{
			if (Fixup.Kind != ERelocation::Resource)
			{
				continue;
			}
			FResourceSlot& Slot = Package.Resources[Fixup.Index];
			if (Slot.Kind != TEXT("SkeletalMesh"))
			{
				continue;
			}
			FLayoutPass Pass(Profile, IsCancelled);
			if (!FitSlot(Package, Index + 1, Slot, Pass, Error))
			{
				Error =
				    FString::Printf(TEXT("Skeletal mesh %s.%s: %s"), *Package.PackageName, *Object.ObjectName, *Error);
				return false;
			}
			if (!Pass.Output.IsEmpty())
			{
				Remaining += Slot.Input.Num() - Pass.Output.Num();
				if (Remaining < 0)
				{
					Error = TEXT("Skeletal mesh sections exceed the portable package budget.");
					return false;
				}
				Slot.Input = MoveTemp(Pass.Output);
			}
			break;
		}
	}
	return true;
}
} // namespace ModContent::SkinLayout
