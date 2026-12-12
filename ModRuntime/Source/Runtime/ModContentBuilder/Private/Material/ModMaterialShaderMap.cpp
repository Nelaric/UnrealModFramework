// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialShaderMap.cpp
 * @brief Builds UE material resource spans from trusted native maps.
 * @details Uses the running engine's type layouts, shader pointer table
 * and native code resources. No editor shader compiler is linked.
 */
#include "ModMaterialShaderMap.h"

#include "Compression/CompressedBuffer.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Memory/CompositeBuffer.h"
#include "Serialization/MemoryImage.h"
#include "Serialization/MemoryImageWriter.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderCodeLibrary.h"
#include "ShaderCore.h"

namespace ModContent::MaterialMaps
{
namespace
{
constexpr int32 MaxShaderBytes = 256 * 1024 * 1024;
constexpr int32 MaxShaderNames = 1024 * 1024;
constexpr int32 MaxShaderCount = 1024 * 1024;

/// Bounds both the intermediate resource block and its outer name table.
class FBoundedWriter : public FMemoryWriter
{
public:
	explicit FBoundedWriter(TArray<uint8>& Out) : FMemoryWriter(Out, true)
	{
	}

	void Serialize(void* Data, int64 Count) override
	{
		if (IsError() || Count < 0 || Tell() < 0 || Tell() > MaxShaderBytes - Count)
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Data, Count);
	}
};

/// UE material resources own their name pool outside the package map.
class FShaderWriter final : public FBoundedWriter
{
public:
	explicit FShaderWriter(TArray<uint8>& Out) : FBoundedWriter(Out)
	{
	}

	using FBoundedWriter::operator<<;

	FArchive& operator<<(FName& Name) override
	{
		const FNameEntryId Display = Name.GetDisplayIndex();
		int32 Index = 0;
		if (const int32* Existing = Indices.Find(Display))
		{
			Index = *Existing;
		}
		else
		{
			if (Names.Num() >= MaxShaderNames)
			{
				SetError();
				return *this;
			}
			Index = Names.Add(Name);
			Indices.Add(Display, Index);
		}
		int32 Number = Name.GetNumber();
		*this << Index << Number;
		return *this;
	}

	void WritePool(FArchive& Target) const
	{
		int32 Count = Names.Num();
		Target << Count;
		for (FName Name : Names)
		{
			Name.GetDisplayNameEntry()->Write(Target);
		}
	}

private:
	TArray<FName> Names;
	TMap<FNameEntryId, int32> Indices;
};

bool WriteInlineCode(FArchive& Writer, const FShaderMapResourceCode& Code, FSHAHash& Digest)
{
	TArray<FSHAHash> Hashes = Code.ShaderHashes;
	if (Digest != Code.ResourceHash || Code.ShaderCodeResources.Num() != Hashes.Num())
	{
		return false;
	}
	int32 Count = Hashes.Num();
	Writer << Digest << Hashes << Count;
	for (const auto& Entry : Code.ShaderCodeResources)
	{
		const FCompositeBuffer Buffers = Entry.GetCacheBuffer();
		const auto Segments = Buffers.GetSegments();
		if (Segments.Num() != 2 || Segments[0].GetSize() == 0 || Segments[1].GetSize() == 0 ||
		    Buffers.GetSize() > MaxShaderBytes)
		{
			return false;
		}
		FSharedBuffer Header = Segments[0];
		FSharedBuffer Shader = Segments[1];
		FCompressedBuffer NoSymbols;
		Writer << Header << Shader << NoSymbols;
		if (Writer.IsError())
		{
			return false;
		}
	}
	return true;
}

bool WriteCode(FArchive& Writer, const FVariant& Variant, FName Platform)
{
	FShaderMapResource& Resource = *Variant.Map->GetResource();
	if (Resource.GetNumShaders() <= 0 || Resource.GetNumShaders() > MaxShaderCount)
	{
		return false;
	}
	FSHAHash Digest = Variant.CodeHash;
	bool bShared = Variant.InlineCode == nullptr;
	Writer << bShared << Platform;
	if (!bShared)
	{
		return WriteInlineCode(Writer, *Variant.InlineCode, Digest);
	}

	// The backing library can be closed after capture. A stale shared
	// lookup would produce a material with no usable program at load.
	auto Resolved = FShaderCodeLibrary::LoadResource(Digest, nullptr);
	if (!Resolved || Resolved->GetPlatform() != Resource.GetPlatform() ||
	    Resolved->GetNumShaders() != Resource.GetNumShaders() || OrderedCodeHash(*Resolved) != Digest)
	{
		return false;
	}
	Writer << Digest;
	return !Writer.IsError();
}

bool WriteNativeVariant(FArchive& Writer, const FTypeLayoutDesc& Type, const FVariant& Variant, FName Platform)
{
	const FMaterialShaderMap& Map = *Variant.Map;
	const FMaterialShaderMapId& Id = Map.GetShaderMapId();
	if (!Map.GetContent() || !Map.GetResource() || !Id.LayoutParams.IsCurrentPlatform() ||
	    FDataDrivenShaderPlatformInfo::GetName(Map.GetShaderPlatform()) != Platform ||
	    Map.GetFrozenContentSize() > MaxShaderBytes)
	{
		return false;
	}

	bool bCooked = true;
	bool bValid = true;
	uint8 Quality = uint8(Id.QualityLevel);
	int32 Feature = int32(Id.FeatureLevel);
	FSHAHash Identity = Id.CookedShaderMapIdHash;
	FPlatformTypeLayoutParameters Layout = Id.LayoutParams;
	Writer << bCooked << bValid << Quality << Feature << Identity << Layout;

	// Rebuild frozen references from the trusted shader map. Its type
	// layout includes material and mesh shader bindings, uniform
	// expressions, vertex factories and the target permutation table.
	FShaderMapPointerTable Pointers;
	FMemoryImage Image;
	Image.PrevPointerTable = &Map.GetPointerTable();
	Image.PointerTable = &Pointers;
	Image.TargetLayoutParameters = Layout;
	FMemoryImageWriter ImageWriter(Image);
	ImageWriter.WriteRootObject(Map.GetContent(), Type);
	FMemoryImageResult Result;
	Image.Flatten(Result, true);
	if (Result.Bytes.IsEmpty() || Result.Bytes.Num() > MaxShaderBytes - Writer.Tell())
	{
		return false;
	}
	Result.SaveToArchive(Writer);
	return !Writer.IsError() && WriteCode(Writer, Variant, Platform);
}
} // namespace

FSHAHash OrderedCodeHash(FShaderMapResource& Resource)
{
	if (Resource.GetNumShaders() <= 0 || Resource.GetNumShaders() > MaxShaderCount)
	{
		return {};
	}
	FSHA1 Hasher;
	for (int32 Index = 0; Index < Resource.GetNumShaders(); ++Index)
	{
		FSHAHash Hash = Resource.GetShaderHash(Index);
		Hasher.Update(Hash.Hash, sizeof(Hash.Hash));
	}
	FSHAHash Digest;
	Hasher.Final();
	Hasher.GetHash(Digest.Hash);
	return Digest;
}

bool WriteShaderMaps(const FProgram& Program, FName Platform, bool bForceNanite, TArray<uint8>& Out, FString& Error)
{
	const auto* Type = FTypeLayoutDesc::Find(FHashedName(TEXT("FMaterialShaderMapContent")).GetHash());
	if (!Type || Type->Size != sizeof(FMaterialShaderMapContent) || Program.Variants.IsEmpty() ||
	    Program.Variants.Num() > int32(EMaterialQualityLevel::Num) + 1)
	{
		Error = TEXT("The running renderer cannot encode this material shader layout.");
		return false;
	}

	TArray<FMaterialResourceLocOnDisk> Locations;
	TArray<uint8> Body;
	FShaderWriter Resources(Body);
	for (const FVariant& Variant : Program.Variants)
	{
		const FMaterialShaderMapId& Id = Variant.Map->GetShaderMapId();
		Locations.Add(
		    FMaterialResourceLocOnDisk{uint32(Resources.Tell()), uint8(Id.FeatureLevel), uint8(Id.QualityLevel)});
		if (!WriteNativeVariant(Resources, *Type, Variant, Platform))
		{
			Error = TEXT("The native shader map, bindings or shader library are unavailable for this material.");
			return false;
		}
	}

	FBoundedWriter Writer(Out);
	int32 Count = Locations.Num();
	Writer << Count;
	Resources.WritePool(Writer);
	Writer << Locations << Body;
	if (Program.bBaseMaterial)
	{
		Writer << bForceNanite;
	}
	if (Writer.IsError())
	{
		Error = TEXT("Material shader resource data exceeds the native output budget.");
		return false;
	}
	return true;
}
} // namespace ModContent::MaterialMaps
