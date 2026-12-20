// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkinLayout.cpp
 * @brief Fits skeletal sections to the device before native buffer creation.
 * @details The original slot stays intact until all of its LODs have been
 * mapped. CPU morph exports and runtime material overrides follow the same
 * layout as the GPU streams.
 */
#include "ModSkinLayout.h"

#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent::SkinLayout
{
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
	const int32 Limit;
	TFunctionRef<bool()> IsCancelled;
	TArray<FRemap> Lods;
	TArray<uint8> Output;
	int32 Copied = 0;
	bool bSplit = false;

	FLayoutPass(int32 InLimit, TFunctionRef<bool()> InCancelled) : Limit(InLimit), IsCancelled(InCancelled)
	{
	}

	bool Rewrite(FBytes Input, const SkeletalMeshIR::FHeader& Mesh, FMemoryReaderView& Reader, FString& Error)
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
			if (!Lod.Sections.ContainsByPredicate([this](const FSourceSection& Section)
			                                      { return Section.Bones.Num() > Limit; }))
			{
				continue;
			}
			// The first copy retains the header, streaming limits and parents.
			Writer.Serialize(const_cast<uint8*>(Input.GetData()) + Copied, Start - Copied);
			FLayout Layout;
			if (!PlanLod(Lod, Limit, Layout, IsCancelled, Error) ||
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
	SkeletalMeshIR::FStreaming Streaming;
	const bool bStreamable = Slot.Version == SkeletalMeshIR::StreamableVersion;
	if ((Slot.Version != SkeletalMeshIR::Version && !bStreamable) || Slot.Input.Num() > SkeletalMeshIR::MaxBytes ||
	    !Header.Serialize(Reader) || (bStreamable && !Streaming.Serialize(Reader, Header)) || Pass.Limit <= 0 ||
	    Header.BoneCount * 4 > Reader.TotalSize() - Reader.Tell())
	{
		Error = TEXT("Invalid skeletal mesh descriptor or device bone limit.");
		return false;
	}
	if (Header.BoneCount <= Pass.Limit)
	{
		return true;
	}
	Reader.Seek(Reader.Tell() + Header.BoneCount * 4);
	if (!Pass.Rewrite(Slot.Input, Header, Reader, Error))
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

bool FitBonePalettes(FPortablePackage& Package, const FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled,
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
			FLayoutPass Pass(Profile.MaxSkinBones, IsCancelled);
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
