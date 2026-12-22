// Copyright (c) 2026 Nelaric Contributors
/** @file ModResourceGraph.cpp
 * @brief Builds a dependency-ordered resource plan, reuses authenticated
 * resources, and replaces slot markers before native package linking.
 */
#include "ModResourceGraph.h"

#include "Animation/ModAnimationBuilder.h"
#include "Audio/ModAudioBuilder.h"
#include "Audio/ModAudioFormat.h"
#include "Audio/ModOpusStream.h"
#include "Font/ModFontFaceFormat.h"
#include "Material/ModMaterialBuilder.h"
#include "Niagara/ModNiagaraBuilder.h"
#include "Niagara/ModVectorFieldFormat.h"
#include "PerPlatform/ModPerPlatformBuilder.h"
#include "Physics/ModPhysicsBuilder.h"
#include "SkeletalMesh/ModSkeletalMeshBuilder.h"
#include "SkeletalMesh/ModSkinLayout.h"
#include "StaticMesh/ModStaticMeshBuilder.h"
#include "Texture/ModRenderTargetBuilder.h"
#include "Texture/ModTextureBuilder.h"

#include "Algo/Reverse.h"
#include "HAL/PlatformMemory.h"
#include "Misc/EngineVersion.h"
#include "ModDerivedData.h"
#include "ModExternalBulk.h"
#include "Serialization/BulkData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent
{
namespace ResourceGraph
{
constexpr int32 MaxResourceNames = 1024 * 1024;
constexpr int64 MaxResourceMetadata = 256 * 1024 * 1024;

bool Cancel(FString& Error)
{
	Error = TEXT("Portable resource preparation was cancelled or timed out.");
	return false;
}

// Each builder declares just the target axes that affect its native bytes.
// Package layout, container type and unrelated shader settings are excluded.
void TextureSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(LexToString(Profile.MaxTextureDimension));
	Fields.Add(LexToString(Profile.bDxt5Normals));
	Fields.Add(LexToString(Profile.bVirtualTexturing));
	Fields.Add(LexToString(Profile.bTextureStreaming));
	Fields.Add(LexToString(Profile.MinResidentTextureMips));
	Fields.Append(Profile.PixelFormats);
}

void StaticMeshSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(LexToString(Profile.bKeepMobileMinLOD));
	Fields.Add(LexToString(Profile.bRayTracing));
	Fields.Add(LexToString(Profile.bNanite));
	Fields.Add(LexToString(Profile.bLumen));
	Fields.Add(LexToString(Profile.bDistanceFields));
	Fields.Add(LexToString(Profile.bStaticMeshStreaming));
	if (Profile.bStaticMeshStreaming)
	{
		// Normalize config order before hashing the effective group limits.
		TArray<FString> Groups;
		Profile.StaticMeshStreamedLods.GenerateKeyArray(Groups);
		Groups.Sort();
		for (const FString& Group : Groups)
		{
			Fields.Add(Group);
			Fields.Add(LexToString(Profile.StaticMeshStreamedLods.FindChecked(Group)));
		}
	}
}

void SkeletalMeshSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(Profile.FeatureLevel);
	Fields.Add(LexToString(Profile.bKeepSkeletalMobileMinLOD));
	Fields.Add(LexToString(Profile.bSkeletalMeshStreaming));
	Fields.Add(LexToString(Profile.bStreamSkeletalMeshLodsByDefault));
	Fields.Add(LexToString(Profile.bNanite));
	Fields.Add(LexToString(Profile.bRayTracing));
	Fields.Add(LexToString(Profile.MaxSkinBones));
	Fields.Add(LexToString(Profile.DefaultBoneInfluenceLimit));
	Fields.Add(LexToString(Profile.bUnlimitedBoneInfluences));
	Fields.Add(LexToString(Profile.UnlimitedInfluencesThreshold));
	Fields.Add(LexToString(Profile.RecomputeTangents));
}

void AnimationSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(LexToString(Profile.bStripAnimationFrames));
	Fields.Add(LexToString(Profile.bStripAnimationFrames && Profile.bStripOddAnimationFrames));
}

void PhysicsSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(LexToString(Profile.DefaultShapeComplexity));
	Fields.Add(LexToString(Profile.bSupportUVFromHitResults));
}

void SourceBusSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(LexToString(Profile.bAudioStreaming));
}

void AudioSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(LexToString(Profile.bAudioStreaming));
	Fields.Add(Profile.AudioFormatSuffix);
	Fields.Add(LexToString(Profile.AudioChunkSize));
	for (int32 Rate : Profile.AudioSampleRates)
	{
		Fields.Add(LexToString(Rate));
	}
}

bool BuildVectorField(const FResourceSlot& Slot, const FModPlatformProfile&, FResourceArtifact& Out, FString& Error)
{
	VectorField::FGrid Grid;
	TConstArrayView<uint8> Samples;
	if (!VectorField::Read(Slot, Grid, Samples))
	{
		Error = TEXT("Invalid static vector field payload.");
		return false;
	}
	// UVectorFieldStatic consumes one inline byte bulk during PostLoad.
	// UE builds its own CPU layout before releasing the volume to the RHI.
	FMemoryWriter Writer(Out.Bytes, true);
	uint32 Flags = BULKDATA_ForceInlinePayload | BULKDATA_SingleUse;
	int32 Bytes = Samples.Num();
	int64 Offset = 0;
	Writer << Flags << Bytes << Bytes << Offset;
	Out.Bytes.Append(Samples.GetData(), Bytes);
	return !Writer.IsError();
}

bool BuildFontFace(const FResourceSlot& Slot, const FModPlatformProfile&, FResourceArtifact& Out, FString& Error)
{
	TConstArrayView<uint8> File;
	if (!FontFace::ReadFile(Slot, File))
	{
		Error = TEXT("Invalid font face payload.");
		return false;
	}
	// The font data belongs in the mounted .ufont. The package reader
	// consumes just the cooked and inline flags after the UObject data.
	FMemoryWriter Writer(Out.Bytes, true);
	bool bCooked = true;
	bool bInline = false;
	Writer << bCooked << bInline;
	return !Writer.IsError();
}

/// One native encoder and its cache dependencies per resource kind.
struct FResourceBuilder
{
	const TCHAR* Kind;
	const TCHAR* EncoderIdentity;
	bool (*Build)(const FResourceSlot&, const FModPlatformProfile&, FResourceArtifact&, FString&);
	void (*AddSettings)(const FModPlatformProfile&, TArray<FString>&);
	bool (*AddSlotSettings)(const FResourceSlot&, const FModPlatformProfile&, TArray<FString>&, FString&) = nullptr;

	FString TargetKey(const FModPlatformProfile& Profile) const
	{
		TArray<FString> Fields{TEXT("UMF.NativeResource"),
		                       Kind,
		                       EncoderIdentity,
		                       LexToString(ContentVersion),
		                       FEngineVersion::Current().ToString(),
		                       Profile.ContractDigest,
		                       Profile.Platform,
		                       Profile.Architecture};
		if (AddSettings)
		{
			AddSettings(Profile, Fields);
		}
		return CacheKey(Fields);
	}
};

constexpr FResourceBuilder Builders[] = {
    {TEXT("Texture"), TEXT(UMF_TEXTURE_ENCODER), BuildTexture, TextureSettings, AppendTextureMipKey},
    {TEXT("Material"), TEXT(UMF_MATERIAL_ENCODER), BuildMaterial, MaterialSettings},
    {TEXT("NiagaraGPU"), TEXT(UMF_NIAGARA_ENCODER), BuildNiagaraProgram, NiagaraSettings},
    {VectorField::Kind, TEXT(UMF_VECTOR_FIELD_ENCODER), BuildVectorField, nullptr},
    {TEXT("StaticMesh"), TEXT(UMF_STATIC_MESH_ENCODER), BuildStaticMesh, StaticMeshSettings},
    {TEXT("SkeletalMesh"), TEXT(UMF_SKELETAL_MESH_ENCODER), BuildSkeletalMesh, SkeletalMeshSettings},
    {TEXT("Audio"), TEXT(UMF_AUDIO_ENCODER), BuildAudio, AudioSettings, Sound::AppendCodecKey},
    {FontFace::Kind, TEXT(UMF_FONT_ENCODER), BuildFontFace, nullptr},
    {Sound::SourceBusKind, TEXT(UMF_AUDIO_ENCODER), BuildSourceBus, SourceBusSettings},
    {TEXT("Animation"), TEXT(UMF_ANIMATION_ENCODER), BuildAnimation, AnimationSettings},
    {TEXT("Physics"), TEXT(UMF_PHYSICS_ENCODER), BuildPhysics, PhysicsSettings},
    {TEXT("PerPlatform"), TEXT(UMF_PER_PLATFORM_ENCODER), BuildPerPlatform, nullptr},
};

/// Plan indices refer to the validated input slots, even after sorting.
struct FResourcePlan
{
	TArray<int32> Order;
	TArray<FString> Keys;
	TArray<const FResourceBuilder*> Encoders;

	// Eliminate dependents first, then invert the order. This needs neither
	// recursive calls nor a copy of the graph with reversed edges.
	bool Schedule(TConstArrayView<FResourceSlot> Slots)
	{
		TArray<int32> Users;
		Users.SetNumZeroed(Slots.Num());
		for (const auto& Slot : Slots)
		{
			for (int32 Index : Slot.Dependencies)
			{
				++Users[Index];
			}
		}
		Order.Reserve(Slots.Num());
		for (int32 Index = 0; Index < Slots.Num(); ++Index)
		{
			if (Users[Index] == 0)
			{
				Order.Add(Index);
			}
		}
		for (int32 Cursor = 0; Cursor < Order.Num(); ++Cursor)
		{
			for (int32 Index : Slots[Order[Cursor]].Dependencies)
			{
				if (--Users[Index] == 0)
				{
					Order.Add(Index);
				}
			}
		}
		Algo::Reverse(Order);
		return Order.Num() == Slots.Num();
	}

	bool Prepare(TConstArrayView<FResourceSlot> Slots, const FModPlatformProfile& Profile,
	             TFunctionRef<bool()> IsCancelled, FString& Error)
	{
		if (!Schedule(Slots))
		{
			Error = TEXT("Cannot schedule all resource prerequisites.");
			return false;
		}
		FString Targets[UE_ARRAY_COUNT(Builders)];
		Keys.SetNum(Slots.Num());
		Encoders.SetNumZeroed(Slots.Num());
		for (int32 Index : Order)
		{
			if (IsCancelled())
			{
				return Cancel(Error);
			}
			const FResourceSlot& Slot = Slots[Index];
			for (int32 I = 0; I < UE_ARRAY_COUNT(Builders); ++I)
			{
				if (!Slot.Kind.Equals(Builders[I].Kind, ESearchCase::CaseSensitive))
				{
					continue;
				}
				Encoders[Index] = &Builders[I];
				if (Targets[I].IsEmpty())
				{
					Targets[I] = Builders[I].TargetKey(Profile);
				}
				const FString InputHash = Digest(Slot.Input);
				if (Targets[I].IsEmpty() || InputHash.IsEmpty())
				{
					break;
				}
				TArray<FString> Fields{Targets[I], InputHash};
				if (Builders[I].AddSlotSettings && !Builders[I].AddSlotSettings(Slot, Profile, Fields, Error))
				{
					return false;
				}
				Fields.Reserve(Fields.Num() + Slot.Dependencies.Num());
				for (int32 Dependency : Slot.Dependencies)
				{
					Fields.Add(Keys[Dependency]);
				}
				Keys[Index] = CacheKey(Fields);
				break;
			}
			if (Keys[Index].IsEmpty())
			{
				Error =
				    (Encoders[Index] ? TEXT("Failed to hash resource inputs for ") : TEXT("Unknown resource kind: ")) +
				    Slot.Kind;
				return false;
			}
		}
		return true;
	}
};

// Both resident and streamed records use three counts before the
// metadata and a fixed pair of lengths at the end of the record.
constexpr int32 ResourceCountsSize = 3 * sizeof(int32);
constexpr int32 ResourceTrailerSize = 2 * sizeof(int32);

bool ReadCachedResource(const FString& Key, FResourceArtifact& Out)
{
	TArray<uint8> Record;
	if (!ReadDerivedData(ECacheLayer::Resource, Key, Record) || Record.Num() < ResourceCountsSize + ResourceTrailerSize)
	{
		return false;
	}
	FMemoryReader Reader(Record, true);
	Reader.ArMaxSerializeSize = NAME_SIZE;
	const int32 Trailer = Record.Num() - ResourceTrailerSize;
	Reader.Seek(Trailer);
	int32 BulkSize = 0, Size = 0;
	Reader << BulkSize << Size;
	if (Reader.IsError() || BulkSize < 0 || BulkSize > Trailer - ResourceCountsSize || Size <= 0 ||
	    Size > Trailer - BulkSize - ResourceCountsSize || Trailer - BulkSize - Size > MaxResourceMetadata)
	{
		return false;
	}
	Reader.Seek(BulkSize + Size);
	int32 Names = 0, Fixups = 0, BulkFixups = 0;
	Reader << Names << Fixups << BulkFixups;
	if (Reader.IsError() || BulkFixups < 0 || (BulkFixups == 0) != (BulkSize == 0) || BulkFixups > BulkSize ||
	    BulkFixups > MaxResourceFixups)
	{
		return false;
	}
	// Every name reference occupies eight native bytes. Every nonempty
	// external span needs a separate header in the same stream. Reject
	// impossible counts before allocating either fixup array.
	if (Names < 0 || Names > MaxResourceNames || Fixups < 0 || Fixups > MaxResourceFixups - BulkFixups ||
	    Fixups * 8 + BulkFixups * ExternalBulkHeaderSize > Size ||
	    Names * 4 + Fixups * 12 + BulkFixups * 4 > Trailer - Reader.Tell())
	{
		return false;
	}
	FResourceArtifact Cached;
	Cached.Names.Reserve(Names);
	for (int32 Index = 0; Index < Names; ++Index)
	{
		Reader << Cached.Names.AddDefaulted_GetRef();
		if (Reader.IsError())
		{
			return false;
		}
	}
	if (Reader.Tell() + Fixups * 12 + BulkFixups * 4 != Trailer)
	{
		return false;
	}
	Cached.Relocations.SetNum(Fixups);
	for (FRelocation& Fixup : Cached.Relocations)
	{
		Fixup.Kind = ERelocation::Name;
		Reader << Fixup.Offset << Fixup.Index << Fixup.Number;
	}
	Cached.BulkOffsets.SetNumUninitialized(BulkFixups);
	for (int32& Position : Cached.BulkOffsets)
	{
		Reader << Position;
	}
	if (Reader.IsError() || Reader.Tell() != Trailer)
	{
		return false;
	}
	if (BulkSize)
	{
		Cached.Bytes.Append(Record.GetData() + BulkSize, Size);
		Record.SetNum(BulkSize);
		Cached.Bulk = MoveTemp(Record);
	}
	else
	{
		Record.SetNum(Size, EAllowShrinking::No);
		Cached.Bytes = MoveTemp(Record);
	}
	Out = MoveTemp(Cached);
	return true;
}

void StoreResource(const FString& Key, FResourceArtifact& Resource, int64 MetadataBytes)
{
	int32 Size = Resource.Bytes.Num();
	int32 BulkSize = Resource.Bulk.Num();
	int32 Names = Resource.Names.Num();
	int32 Fixups = Resource.Relocations.Num();
	int32 BulkFixups = Resource.BulkOffsets.Num();
	// Keep the large payload at the beginning so a cache hit can reuse it.
	TArray<uint8>& Record = BulkSize ? Resource.Bulk : Resource.Bytes;
	if (BulkSize)
	{
		// The caller already bounded this sum. Reserve the metadata once
		// to avoid geometric growth of a potentially large sample buffer.
		Record.Reserve(BulkSize + Size + static_cast<int32>(MetadataBytes));
	}
	FMemoryWriter Writer(Record, true, true);
	if (BulkSize)
	{
		Writer.Serialize(Resource.Bytes.GetData(), Size);
	}
	Writer << Names << Fixups << BulkFixups;
	for (FString& Name : Resource.Names)
	{
		Writer << Name;
	}
	for (FRelocation& Fixup : Resource.Relocations)
	{
		Writer << Fixup.Offset << Fixup.Index << Fixup.Number;
	}
	for (int32& Position : Resource.BulkOffsets)
	{
		Writer << Position;
	}
	Writer << BulkSize << Size;
	if (!Writer.IsError())
	{
		// Unwritable derived data must not make the freshly built resource unusable.
		WriteDerivedData(ECacheLayer::Resource, Key, Record);
	}
	Record.SetNum(BulkSize ? BulkSize : Size, EAllowShrinking::No);
}

// Check the producer's output protocol before saving it or relocating
// it, including when authenticated records originated in a prior process.
bool ValidResource(const FResourceArtifact& Resource, int64& MetadataBytes)
{
	if (Resource.Bytes.IsEmpty() || Resource.Bytes.Num() > MaxSectionSize - Resource.Bulk.Num() ||
	    Resource.Names.Num() > MaxResourceNames ||
	    Resource.Relocations.Num() > MaxResourceFixups - Resource.BulkOffsets.Num())
	{
		return false;
	}
	MetadataBytes = ResourceCountsSize + ResourceTrailerSize + int64(Resource.Relocations.Num()) * sizeof(FRelocation) +
	                int64(Resource.BulkOffsets.Num()) * sizeof(int32);
	for (const FString& Name : Resource.Names)
	{
		int32 NullIndex;
		if (Name.IsEmpty() || Name.Len() >= NAME_SIZE || FStringView(Name).FindChar(0, NullIndex))
		{
			return false;
		}
		MetadataBytes += sizeof(FString) + 4 + int64(Name.Len() + 1) * 4;
	}
	int32 Start = 0;
	for (const FRelocation& Fixup : Resource.Relocations)
	{
		if (Fixup.Kind != ERelocation::Name || Fixup.Number < 0 || !Resource.Names.IsValidIndex(Fixup.Index) ||
		    Fixup.Offset < Start || Fixup.Offset > Resource.Bytes.Num() - 8 ||
		    !FMemory::MemIsZero(Resource.Bytes.GetData() + Fixup.Offset, 8))
		{
			return false;
		}
		Start = Fixup.Offset + 8;
	}
	return MetadataBytes <= MaxResourceMetadata && ValidateExternalBulk(Resource);
}

bool BuildResources(const FResourcePlan& Plan, const FPortablePackage& Package, const FModPlatformProfile& Profile,
                    TFunctionRef<bool()> IsCancelled, TArray<FResourceArtifact>& Resources, FString& Error)
{
	int64 MetadataLeft = MaxResourceMetadata;
	int32 BytesLeft = MaxSectionSize;
	int32 NamesLeft = MaxResourceNames - Package.Names.Num();
	Resources.SetNum(Package.Resources.Num());
	for (int32 Index : Plan.Order)
	{
		if (IsCancelled())
		{
			return Cancel(Error);
		}
		const FResourceSlot& Slot = Package.Resources[Index];
		const FString& Key = Plan.Keys[Index];
		FResourceArtifact& Resource = Resources[Index];
		int64 MetadataBytes = 0;
		// Selecting a scalar or emitting the two font flags costs less than
		// opening a persistent cache record. Their inputs still key the package.
		const bool bCache =
		    Plan.Encoders[Index]->Build != BuildPerPlatform && Plan.Encoders[Index]->Build != BuildFontFace;
		const bool bHit = bCache && ReadCachedResource(Key, Resource) && ValidResource(Resource, MetadataBytes);
		if (!bHit)
		{
			Resource = {};
			if (!Plan.Encoders[Index]->Build(Slot, Profile, Resource, Error))
			{
				Error = FString::Printf(TEXT("Resource %d (%s) in '%s': %s"), Index, *Slot.Kind, *Package.PackageName,
				                        *Error);
				return false;
			}
			if (!ValidResource(Resource, MetadataBytes))
			{
				Error = TEXT("Invalid native resource or fixup produced by ") + Slot.Kind;
				return false;
			}
		}
		MetadataLeft -= MetadataBytes;
		NamesLeft -= Resource.Names.Num();
		BytesLeft -= Resource.Bytes.Num() + Resource.Bulk.Num();
		if (MetadataLeft < 0 || NamesLeft < 0 || BytesLeft < 0)
		{
			Error = TEXT("Materialized package exceeds the resource budget.");
			return false;
		}
		if (IsCancelled())
		{
			return Cancel(Error);
		}
		if (bCache && !bHit && MetadataBytes <= MaxSectionSize - Resource.Bytes.Num() - Resource.Bulk.Num())
		{
			StoreResource(Key, Resource, MetadataBytes);
		}
	}
	return true;
}

/// Uncommitted edit to an export containing at least one slot marker.
struct FReplacement
{
	FPortableExport* Export = nullptr;
	TArray<uint8> Data;
	TArray<FRelocation> Relocations;
	int32 ScriptStart = 0;
	int32 ScriptEnd = 0;

	void Expand(FPortableExport& Object, TConstArrayView<FResourceArtifact> Resources, int32 Size, int32 Count)
	{
		Export = &Object;
		Data.Reserve(Size);
		Relocations.Reserve(Count);
		ScriptStart = Object.ScriptStart;
		ScriptEnd = Object.ScriptEnd;
		int32 Cursor = 0;
		int32 Delta = 0;
		for (FRelocation Fixup : Object.Relocations)
		{
			if (Fixup.Kind != ERelocation::Resource)
			{
				Fixup.Offset += Delta;
				Relocations.Add(Fixup);
				continue;
			}
			Data.Append(Object.Data.GetData() + Cursor, Fixup.Offset - Cursor);
			Cursor = Fixup.Offset + 1;
			const FResourceArtifact& Resource = Resources[Fixup.Index];
			for (FRelocation Symbol : Resource.Relocations)
			{
				Symbol.Offset += Data.Num();
				Relocations.Add(Symbol);
			}
			Data.Append(Resource.Bytes);
			const int32 Growth = Resource.Bytes.Num() - 1;
			Delta += Growth;
			// Boundaries belong to the original stream. A marker at the
			// start belongs to the range, while one at its end does not.
			if (Fixup.Offset < Object.ScriptStart)
			{
				ScriptStart += Growth;
			}
			if (Fixup.Offset < Object.ScriptEnd)
			{
				ScriptEnd += Growth;
			}
		}
		Data.Append(Object.Data.GetData() + Cursor, Object.Data.Num() - Cursor);
	}

	void Commit()
	{
		Export->Data = MoveTemp(Data);
		Export->Relocations = MoveTemp(Relocations);
		Export->ScriptStart = ScriptStart;
		Export->ScriptEnd = ScriptEnd;
	}
};

bool ReplaceMarkers(FPortablePackage& Package, TArray<FResourceArtifact>& Resources, TArray<uint8>& Bulk,
                    TFunctionRef<bool()> IsCancelled, FString& Error)
{
	// BuildResources bounded the sum of both streams. Use declaration
	// order so all references to a shared slot address the same bytes.
	int32 BulkSize = 0;
	for (const FResourceArtifact& Resource : Resources)
	{
		BulkSize += Resource.Bulk.Num();
	}
	TArray<uint8> Combined;

	// Each slot owns one immutable block of local names. After rebasing
	// these indices, the native linker interns duplicate display names
	// across the package while preserving numbered names and display case.
	int32 NameCount = Package.Names.Num();
	for (FResourceArtifact& Resource : Resources)
	{
		if (IsCancelled())
		{
			return Cancel(Error);
		}
		if (!Resource.Bulk.IsEmpty())
		{
			const int64 Base = Combined.Num();
			for (const int32 Position : Resource.BulkOffsets)
			{
				uint8* Field = Resource.Bytes.GetData() + Position;
				const int64 Offset = Base + FPlatformMemory::ReadUnaligned<int64>(Field);
				FMemory::Memcpy(Field, &Offset, sizeof(Offset));
			}
			if (Resource.Bulk.Num() == BulkSize)
			{
				Combined = MoveTemp(Resource.Bulk);
			}
			else
			{
				Combined.Reserve(BulkSize);
				Combined.Append(Resource.Bulk);
				Resource.Bulk.Empty();
			}
		}
		for (FRelocation& Name : Resource.Relocations)
		{
			Name.Index += NameCount;
		}
		NameCount += Resource.Names.Num();
	}

	int64 BytesLeft = MaxSectionSize - BulkSize;
	int64 FixupsLeft = MaxResourceMetadata / sizeof(FRelocation);
	TArray<FReplacement> Replacements;
	for (FPortableExport& Object : Package.Exports)
	{
		if (IsCancelled())
		{
			return Cancel(Error);
		}
		// Resource streams can expand well beyond their markers. Charge
		// the full expansion, including nested names, before allocating.
		int64 Size = Object.Data.Num();
		int64 Count = Object.Relocations.Num();
		bool bReplace = false;
		for (const FRelocation& Fixup : Object.Relocations)
		{
			if (Fixup.Kind == ERelocation::Resource)
			{
				const FResourceArtifact& Resource = Resources[Fixup.Index];
				Size += Resource.Bytes.Num() - 1;
				Count += Resource.Relocations.Num() - 1;
				bReplace = true;
			}
		}
		if (Size > BytesLeft || Count > MaxResourceFixups || Count > FixupsLeft)
		{
			Error = TEXT("Excessive resource expansion in export ") + Object.ObjectName;
			return false;
		}
		BytesLeft -= Size;
		FixupsLeft -= Count;
		if (bReplace)
		{
			Replacements.AddDefaulted_GetRef().Expand(Object, Resources, static_cast<int32>(Size),
			                                          static_cast<int32>(Count));
		}
	}
	if (IsCancelled())
	{
		return Cancel(Error);
	}
	Package.Names.Reserve(NameCount);
	for (FResourceArtifact& Resource : Resources)
	{
		Package.Names.Append(MoveTemp(Resource.Names));
	}
	for (FReplacement& Replacement : Replacements)
	{
		Replacement.Commit();
	}
	Package.Resources.Empty();
	Bulk = MoveTemp(Combined);
	return true;
}
} // namespace ResourceGraph

FString ComputePackageResourceKey(const FPortablePackage& Package, const FModPlatformProfile& Profile,
                                  uint64& SurfaceBytes, FString& Error)
{
	ResourceGraph::FResourcePlan Plan;
	// Check surface limits before a cache hit can bypass the device checks.
	// A vector field needs a sampled volume, not a drawable render target.
	if (!CheckSurfaceBudget(Package, Profile, SurfaceBytes, Error) ||
	    !Plan.Prepare(Package.Resources, Profile, [] { return false; }, Error))
	{
		return {};
	}
	// Slot references index the declared table. A change in scheduler
	// traversal order must not invalidate the package cache.
	Plan.Keys.Add(TEXT("UMF.PackageResources.1"));
	FString Key = CacheKey(Plan.Keys);
	if (Key.IsEmpty())
	{
		Error = TEXT("Cannot hash the package resource graph.");
	}
	return Key;
}

bool MaterializePackage(FPortablePackage& Package, const FModPlatformProfile& Profile, TArray<uint8>& Bulk,
                        TFunctionRef<bool()> IsCancelled, FString& Error)
{
	if (IsCancelled())
	{
		return ResourceGraph::Cancel(Error);
	}
	uint64 SurfaceBytes = 0;
	if (!CheckSurfaceBudget(Package, Profile, SurfaceBytes, Error))
	{
		return false;
	}
	if (Package.Resources.IsEmpty())
	{
		Bulk.Empty();
		return true;
	}
	ResourceGraph::FResourcePlan Plan;
	TArray<FResourceArtifact> Resources;
	// Package keys describe the original graph and the target. Specialize
	// only this materialization copy, before hashing native resource inputs.
	return SkinLayout::FitSkinLayout(Package, Profile, IsCancelled, Error) &&
	       Plan.Prepare(Package.Resources, Profile, IsCancelled, Error) &&
	       ResourceGraph::BuildResources(Plan, Package, Profile, IsCancelled, Resources, Error) &&
	       ResourceGraph::ReplaceMarkers(Package, Resources, Bulk, IsCancelled, Error);
}
} // namespace ModContent
