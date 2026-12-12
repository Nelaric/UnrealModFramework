// Copyright (c) 2026 Nelaric Contributors
/** @file ModResourceGraph.cpp
 * @brief Builds a dependency-ordered resource plan, reuses authenticated
 * resources, and replaces slot markers before native package linking.
 */
#include "ModResourceGraph.h"

#include "Animation/ModAnimationBuilder.h"
#include "Audio/ModAudioBuilder.h"
#include "Audio/ModAudioFormat.h"
#include "Material/ModMaterialBuilder.h"
#include "Niagara/ModNiagaraBuilder.h"
#include "PerPlatform/ModPerPlatformBuilder.h"
#include "Physics/ModPhysicsBuilder.h"
#include "SkeletalMesh/ModSkeletalMeshBuilder.h"
#include "StaticMesh/ModStaticMeshBuilder.h"
#include "Texture/ModRenderTargetBuilder.h"
#include "Texture/ModTextureBuilder.h"

#include "Algo/Reverse.h"
#include "Misc/EngineVersion.h"
#include "ModDerivedData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent
{
namespace ResourceGraph
{
constexpr int32 MaxResourceNames = 1024 * 1024;
constexpr int32 MaxResourceFixups = 4 * 1024 * 1024;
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
	Fields.Append(Profile.PixelFormats);
}

void StaticMeshSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(LexToString(Profile.bKeepMobileMinLOD));
	Fields.Add(LexToString(Profile.bRayTracing));
	Fields.Add(LexToString(Profile.bNanite));
	Fields.Add(LexToString(Profile.bLumen));
	Fields.Add(LexToString(Profile.bDistanceFields));
}

void SkeletalMeshSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(Profile.FeatureLevel);
	Fields.Add(LexToString(Profile.bKeepSkeletalMobileMinLOD));
	Fields.Add(LexToString(Profile.bNanite));
	Fields.Add(LexToString(Profile.bRayTracing));
	Fields.Add(LexToString(Profile.MaxSkinBones));
	Fields.Add(LexToString(Profile.bUnlimitedBoneInfluences));
	Fields.Add(LexToString(Profile.UnlimitedInfluencesThreshold));
	Fields.Add(LexToString(Profile.RecomputeTangents));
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
	Fields.Add(Profile.AudioFormatSuffix);
	Fields.Add(LexToString(Profile.AudioChunkSize));
	for (int32 Rate : Profile.AudioSampleRates)
	{
		Fields.Add(LexToString(Rate));
	}
}

/// A revision identifies one native encoder and its cache dependencies.
struct FResourceBuilder
{
	const TCHAR* Kind;
	uint32 Revision;
	bool (*Build)(const FResourceSlot&, const FModPlatformProfile&, FResourceArtifact&, FString&);
	void (*AddSettings)(const FModPlatformProfile&, TArray<FString>&);

	FString TargetKey(const FModPlatformProfile& Profile) const
	{
		TArray<FString> Fields{TEXT("UMF.Resource.1"), Kind,
		                       LexToString(Revision),  FEngineVersion::Current().ToString(),
		                       Profile.ContractDigest, Profile.Platform,
		                       Profile.Architecture};
		if (AddSettings)
		{
			AddSettings(Profile, Fields);
		}
		return CacheKey(Fields);
	}
};

constexpr FResourceBuilder Builders[] = {
    {TEXT("Texture"), 1, BuildTexture, TextureSettings},
    {TEXT("Material"), 8, BuildMaterial, MaterialSettings},
    {TEXT("NiagaraGPU"), 1, BuildNiagaraProgram, NiagaraSettings},
    {TEXT("StaticMesh"), 1, BuildStaticMesh, StaticMeshSettings},
    {TEXT("SkeletalMesh"), 1, BuildSkeletalMesh, SkeletalMeshSettings},
    {TEXT("Audio"), 1, BuildAudio, AudioSettings},
    {Sound::SourceBusKind, Sound::SourceBusVersion, BuildSourceBus, SourceBusSettings},
    {TEXT("Animation"), 2, BuildAnimation, nullptr},
    {TEXT("Physics"), 2, BuildPhysics, PhysicsSettings},
    {TEXT("PerPlatform"), 1, BuildPerPlatform, nullptr},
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
				TArray<FString> Fields{Targets[I], LexToString(Slot.Version), InputHash};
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

// The cached stream is local to the engine and platform. Put the variable
// metadata and then a fixed-size payload length at the end to reuse the
// allocation for large resources on both cache hits and misses.
bool ReadCachedResource(const FString& Key, FResourceArtifact& Out)
{
	TArray<uint8> Record;
	if (!ReadDerivedData(ECacheLayer::Resource, Key, Record) || Record.Num() < 12)
	{
		return false;
	}
	FMemoryReader Reader(Record, true);
	Reader.ArMaxSerializeSize = NAME_SIZE;
	const int32 Trailer = Record.Num() - 4;
	Reader.Seek(Trailer);
	int32 Size = 0;
	Reader << Size;
	if (Size <= 0 || Size > Trailer - 8 || Trailer - Size > MaxResourceMetadata)
	{
		return false;
	}
	Reader.Seek(Size);
	int32 Names = 0, Fixups = 0;
	Reader << Names << Fixups;
	if (Names < 0 || Names > MaxResourceNames || Fixups < 0 || Fixups > MaxResourceFixups ||
	    Names * 4 + Fixups * 12 > Trailer - Reader.Tell())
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
	if (Reader.Tell() + Fixups * 12 != Trailer)
	{
		return false;
	}
	Cached.Relocations.SetNum(Fixups);
	for (FRelocation& Fixup : Cached.Relocations)
	{
		Fixup.Kind = ERelocation::Name;
		Reader << Fixup.Offset << Fixup.Index << Fixup.Number;
	}
	if (Reader.IsError())
	{
		return false;
	}
	Record.SetNum(Size, EAllowShrinking::No);
	Cached.Bytes = MoveTemp(Record);
	Out = MoveTemp(Cached);
	return true;
}

void StoreResource(const FString& Key, FResourceArtifact& Resource)
{
	int32 Size = Resource.Bytes.Num();
	int32 Names = Resource.Names.Num();
	int32 Fixups = Resource.Relocations.Num();
	FMemoryWriter Writer(Resource.Bytes, true, true);
	Writer << Names << Fixups;
	for (FString& Name : Resource.Names)
	{
		Writer << Name;
	}
	for (FRelocation& Fixup : Resource.Relocations)
	{
		Writer << Fixup.Offset << Fixup.Index << Fixup.Number;
	}
	Writer << Size;
	if (!Writer.IsError())
	{
		// Unwritable derived data must not make the freshly built resource unusable.
		WriteDerivedData(ECacheLayer::Resource, Key, Resource.Bytes);
	}
	Resource.Bytes.SetNum(Size, EAllowShrinking::No);
}

// Check the producer's output protocol before saving it or relocating
// it, including when authenticated records originated in a prior process.
bool ValidResource(const FResourceArtifact& Resource, int64& MetadataBytes)
{
	if (Resource.Bytes.IsEmpty() || Resource.Bytes.Num() > MaxSectionSize || Resource.Names.Num() > MaxResourceNames ||
	    Resource.Relocations.Num() > MaxResourceFixups)
	{
		return false;
	}
	MetadataBytes = 12 + int64(Resource.Relocations.Num()) * sizeof(FRelocation);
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
	return MetadataBytes <= MaxResourceMetadata;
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
		// Selecting an already encoded scalar is cheaper than a file lookup
		// and avoids one persistent file per small per-platform property.
		const bool bCache = Plan.Encoders[Index]->Build != BuildPerPlatform;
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
				Error = TEXT("Invalid native resource or name fixup produced by ") + Slot.Kind;
				return false;
			}
		}
		MetadataLeft -= MetadataBytes;
		NamesLeft -= Resource.Names.Num();
		BytesLeft -= Resource.Bytes.Num();
		if (MetadataLeft < 0 || NamesLeft < 0 || BytesLeft < 0)
		{
			Error = TEXT("Materialized package exceeds the resource budget.");
			return false;
		}
		if (IsCancelled())
		{
			return Cancel(Error);
		}
		if (bCache && !bHit && MetadataBytes <= MaxSectionSize - Resource.Bytes.Num())
		{
			StoreResource(Key, Resource);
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

bool ReplaceMarkers(FPortablePackage& Package, TArray<FResourceArtifact>& Resources, TFunctionRef<bool()> IsCancelled,
                    FString& Error)
{
	// Each slot owns one immutable block of local names. After rebasing
	// these indices, the native linker interns duplicate display names
	// across the package while preserving numbered names and display case.
	int32 NameCount = Package.Names.Num();
	for (FResourceArtifact& Resource : Resources)
	{
		for (FRelocation& Name : Resource.Relocations)
		{
			Name.Index += NameCount;
		}
		NameCount += Resource.Names.Num();
	}

	int64 BytesLeft = MaxSectionSize;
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
	return true;
}
} // namespace ResourceGraph

FString ComputePackageResourceKey(const FPortablePackage& Package, const FModPlatformProfile& Profile,
                                  uint64& SurfaceBytes, FString& Error)
{
	ResourceGraph::FResourcePlan Plan;
	// Render targets have no pixel slot. Validate their descriptions before
	// looking up any cached native package or complete artifact.
	if (!CheckRenderTargets(Package, Profile, SurfaceBytes, Error) ||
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

bool MaterializePackage(FPortablePackage& Package, const FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled,
                        FString& Error)
{
	if (IsCancelled())
	{
		return ResourceGraph::Cancel(Error);
	}
	uint64 SurfaceBytes = 0;
	if (!CheckRenderTargets(Package, Profile, SurfaceBytes, Error))
	{
		return false;
	}
	if (Package.Resources.IsEmpty())
	{
		return true;
	}
	ResourceGraph::FResourcePlan Plan;
	TArray<FResourceArtifact> Resources;
	return Plan.Prepare(Package.Resources, Profile, IsCancelled, Error) &&
	       ResourceGraph::BuildResources(Plan, Package, Profile, IsCancelled, Resources, Error) &&
	       ResourceGraph::ReplaceMarkers(Package, Resources, IsCancelled, Error);
}
} // namespace ModContent
