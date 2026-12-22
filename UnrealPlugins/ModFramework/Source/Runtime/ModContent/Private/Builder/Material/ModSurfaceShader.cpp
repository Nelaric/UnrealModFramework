// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceShader.cpp
 * @brief Specializes native surface maps using verified host bindings.
 * @details Only validated target offsets are used. The executable shader,
 * resource table and non-parameter relocations remain those of the host.
 */
#include "ModMaterialShaderMap.h"

#include "HAL/PlatformMemory.h"
#include "Material/ModSurfaceProgram.h"
#include "MaterialDomain.h"
#include "ModPortableContent.h"
#include "RHIStrings.h"
#include "Serialization/MemoryImage.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent::MaterialMaps
{
namespace
{
// The UE 5.6 memory image encodes a vector as four consecutive float32
// components and a scalar as one. These are byte ranges, not C++ pointers.
static_assert(sizeof(float) == 4 && sizeof(FLinearColor) == 16);
constexpr int32 ColorBytes = sizeof(FLinearColor);
constexpr int32 ScalarBytes = sizeof(float);
constexpr int32 IdentityBytes = sizeof(FSHAHash::Hash);

bool FiniteComponents(const FLinearColor& Value)
{
	return FMath::IsFinite(Value.R) && FMath::IsFinite(Value.G) && FMath::IsFinite(Value.B) && FMath::IsFinite(Value.A);
}

// A native memory image may merge any identical data sections,
// including all-zero defaults and unrelated shader tables. Keep the
// original bytes intact. Resolve the array through UE's layout registry
// and verify the frozen pointer against the public expression accessor.
constexpr int32 ArrayHeader = sizeof(FFrozenMemoryImagePtr) + 2 * sizeof(int32);
static_assert(sizeof(TMemoryImageArray<uint8>) == ArrayHeader);

bool CheckDefaults(const uint8* Image, const FSurfaceLayout& Layout)
{
	if (Layout.DefaultsHeader < 0 || Layout.DefaultsHeader > Layout.ImageSize - ArrayHeader ||
	    Layout.DefaultsSize <= 0 || Layout.DefaultsStart < 0 ||
	    Layout.DefaultsStart > Layout.ImageSize - Layout.DefaultsSize)
	{
		return false;
	}
	const uint8* Header = Image + Layout.DefaultsHeader;
	FFrozenMemoryImagePtr Pointer;
	FMemory::Memcpy(&Pointer, Header, sizeof(Pointer));
	return Pointer.IsFrozen() && Pointer.GetTypeIndex() == INDEX_NONE &&
	       Pointer.GetOffsetFromThis() == Layout.DefaultsStart - Layout.DefaultsHeader &&
	       FPlatformMemory::ReadUnaligned<int32>(Header + sizeof(Pointer)) == Layout.DefaultsSize &&
	       FPlatformMemory::ReadUnaligned<int32>(Header + sizeof(Pointer) + sizeof(int32)) == Layout.DefaultsSize;
}

bool CaptureDefaults(const FUniformExpressionSet& Expressions, const uint8* Image, FSurfaceLayout& Layout)
{
	const FTypeLayoutDesc* Type = FTypeLayoutDesc::Find(FHashedName(TEXT("FUniformExpressionSet")).GetHash());
	const UPTRINT Base = reinterpret_cast<UPTRINT>(Image);
	const UPTRINT Object = reinterpret_cast<UPTRINT>(&Expressions);
	const UPTRINT Data = reinterpret_cast<UPTRINT>(Expressions.GetDefaultParameterData(0));
	if (!Type || Type->Size != sizeof(Expressions) || !Type->Name ||
	    FCString::Strcmp(Type->Name, TEXT("FUniformExpressionSet")) != 0 || Object < Base ||
	    Object - Base >= UPTRINT(Layout.ImageSize) || Data < Base || Data - Base >= UPTRINT(Layout.ImageSize))
	{
		return false;
	}
	for (const FFieldLayoutDesc* Field = Type->Fields; Field; Field = Field->Next)
	{
		if (!Field->Name || FCString::Strcmp(Field->Name, TEXT("DefaultValues")) != 0)
		{
			continue;
		}
		const int64 Header = int64(Object - Base) + Field->Offset;
		if (!Field->Type || Field->Type->Size != ArrayHeader || Field->Offset > sizeof(Expressions) - ArrayHeader ||
		    Header > Layout.ImageSize - ArrayHeader)
		{
			return false;
		}
		Layout.DefaultsHeader = int32(Header);
		Layout.DefaultsStart = int32(Data - Base);
		Layout.DefaultsSize = FPlatformMemory::ReadUnaligned<int32>(Image + Header + sizeof(FFrozenMemoryImagePtr));
		return CheckDefaults(Image, Layout);
	}
	return false;
}

bool CheckIndex(const uint8* Image, const FSurfaceLayout& Layout, int32 Index, int32 Value, int32 Width)
{
	return Index >= 0 && Index <= Layout.ImageSize - int32(sizeof(uint32)) && Value >= Layout.DefaultsStart &&
	       Value - Layout.DefaultsStart <= Layout.DefaultsSize - Width &&
	       FPlatformMemory::ReadUnaligned<uint32>(Image + Index) == uint32(Value - Layout.DefaultsStart);
}

bool SamplesTexture(SurfaceIR::EKind Kind)
{
	return Kind == SurfaceIR::EKind::UnlitTexture || Kind == SurfaceIR::EKind::AdditiveTexture;
}

bool ValidBindings(const FSurfaceLayout& Layout)
{
	if (SamplesTexture(Layout.Kind) != (Layout.Textures[0].Index != INDEX_NONE))
	{
		return false;
	}
	for (int32 I = 0; I < UE_ARRAY_COUNT(Layout.Textures); ++I)
	{
		const auto& Texture = Layout.Textures[I];
		if (Texture.Index == INDEX_NONE)
		{
			continue;
		}
		if ((I && Layout.Kind != SurfaceIR::EKind::AdditiveTexture) || Texture.Field < 0 ||
		    Texture.Field > Layout.ImageSize - int32(sizeof(int32)) ||
		    Texture.Sampler < Texture.Field + int32(sizeof(int32)) || Texture.Sampler >= Layout.ImageSize)
		{
			return false;
		}
		const auto Disjoint = [&](int32 Offset, int32 Width)
		{ return Offset < 0 || int64(Offset) + Width <= Texture.Field || Offset > Texture.Sampler; };
		if (!Disjoint(Layout.DefaultsHeader, ArrayHeader) || !Disjoint(Layout.ColorIndex, sizeof(uint32)) ||
		    !Disjoint(Layout.DefaultsStart, Layout.DefaultsSize))
		{
			return false;
		}
		for (int32 J = 0; J < I; ++J)
		{
			const auto& Previous = Layout.Textures[J];
			if (Previous.Index != INDEX_NONE && !Disjoint(Previous.Field, Previous.Sampler - Previous.Field + 1))
			{
				return false;
			}
		}
	}
	if (Layout.Kind == SurfaceIR::EKind::UnlitTexture)
	{
		return Layout.ColorOffset == INDEX_NONE && Layout.RoughnessOffset == INDEX_NONE;
	}
	if (Layout.ColorOffset < 0 || Layout.ColorOffset > Layout.ImageSize - ColorBytes)
	{
		return false;
	}
	if (Layout.Kind == SurfaceIR::EKind::UnlitColor || SurfaceIR::UsesTint(Layout.Kind))
	{
		return Layout.RoughnessOffset == INDEX_NONE;
	}
	return Layout.Kind == SurfaceIR::EKind::Lit && Layout.RoughnessOffset >= 0 &&
	       Layout.RoughnessOffset <= Layout.ImageSize - ScalarBytes &&
	       (Layout.ColorOffset + ColorBytes <= Layout.RoughnessOffset ||
	        Layout.RoughnessOffset + ScalarBytes <= Layout.ColorOffset);
}

// Only a name physically belonging to a verified global parameter may
// act as an anchor. Its serialized bytes are placeholders, so use the
// address of the live field solely to calculate a checked image offset.
void CaptureName(const FScriptName& Name, FSurfaceNamePatch::ERole Role, const uint8* Image, FSurfaceLayout& Layout)
{
	const UPTRINT Base = reinterpret_cast<UPTRINT>(Image);
	const UPTRINT Field = reinterpret_cast<UPTRINT>(&Name);
	if (Layout.ImageSize < int32(sizeof(Name)) || Field < Base ||
	    Field - Base > UPTRINT(Layout.ImageSize - int32(sizeof(Name))))
	{
		Layout.bCanRename = false;
		return;
	}
	Layout.Names[Role].Field = int32(Field - Base);
}

// All sample fields are identified in the trusted host image. A Mod
// can change the array ordinal for a role, never its native offset.
bool CaptureTexture(const FUniformExpressionSet& Expressions, const uint8* Image, FSurfaceLayout& Layout)
{
	using EType = EMaterialTextureParameterType;
	const int32 Standard = Expressions.GetNumTextures(EType::Standard2D);
	const int32 Virtual = Expressions.GetNumTextures(EType::Virtual);
	const int32 Count = Standard + Virtual;
	if (Count < 1 || Count > (Layout.Kind == SurfaceIR::EKind::AdditiveTexture ? SurfaceIR::TextureRoleCount : 1) ||
	    Expressions.GetVTStacks().Num() != Virtual)
	{
		return false;
	}
	for (const auto& Stack : Expressions.GetVTStacks())
	{
		// No two Mod inputs may be forced to agree on tile or border size.
		if (Stack.IsPreallocatedStack() || Stack.GetNumLayers() != 1)
		{
			return false;
		}
	}
	const TCHAR* Names[] = {FSurfaceNamePatch::SampleName(Layout.Kind), TEXT("UMF_Normal"), TEXT("UMF_Masks"),
	                        TEXT("UMF_Coverage"), TEXT("UMF_Emission")};
	static_assert(UE_ARRAY_COUNT(Names) == SurfaceIR::TextureRoleCount);
	uint32 Occupied = 0;
	for (int32 I = 0; I < Count; ++I)
	{
		const bool bVirtual = I >= Standard;
		const auto Type = bVirtual ? EType::Virtual : EType::Standard2D;
		const FMaterialTextureParameterInfo& Binding =
		    Expressions.GetTextureParameter(Type, bVirtual ? I - Standard : I);
		if (uint32(Binding.TextureIndex) >= uint32(Count) || (Occupied & (1u << Binding.TextureIndex)))
		{
			return false;
		}
		Occupied |= 1u << Binding.TextureIndex;
		int32 Role = 0;
		while (Role < UE_ARRAY_COUNT(Names) && Binding.ParameterInfo != FHashedMaterialParameterInfo(Names[Role]))
		{
			++Role;
		}
		if (Role >= UE_ARRAY_COUNT(Names) || Layout.Textures[Role].Index != INDEX_NONE)
		{
			return false;
		}
		if (Binding.SamplerSource == SSM_Clamp_WorldGroupSettings && !bVirtual && !Role &&
		    Layout.Kind == SurfaceIR::EKind::AdditiveTexture)
		{
			Layout.SamplerMask |= SurfaceIR::AtlasSampler;
		}
		else if (Binding.SamplerSource != SSM_FromTextureAsset)
		{
			return false;
		}
		static_assert(sizeof(Binding.SamplerSource) == 1 && sizeof(Binding.TextureIndex) == 4);
		const UPTRINT Base = reinterpret_cast<UPTRINT>(Image);
		const UPTRINT Index = reinterpret_cast<UPTRINT>(&Binding.TextureIndex);
		const UPTRINT Sampler = reinterpret_cast<UPTRINT>(&Binding.SamplerSource);
		if (Index < Base || Index - Base >= UPTRINT(Layout.ImageSize) || Sampler < Base ||
		    Sampler - Base >= UPTRINT(Layout.ImageSize))
		{
			return false;
		}
		const auto Name = static_cast<FSurfaceNamePatch::ERole>(FSurfaceNamePatch::Sample + Role);
		CaptureName(Binding.ParameterInfo.Name, Name, Image, Layout);
		if (Role == SurfaceIR::CoverageRole)
		{
			Layout.SamplerMask |= SurfaceIR::CoverageSampler;
		}
		else if (Role == SurfaceIR::EmissionRole)
		{
			Layout.SamplerMask |= SurfaceIR::EmissionSampler;
		}
		Layout.SamplerMask |= uint8(bVirtual) << Role;
		Layout.Textures[Role] = {int32(Binding.TextureIndex), int32(Index - Base), int32(Sampler - Base)};
	}
	return Layout.Textures[0].Index != INDEX_NONE;
}

FSHAHash SurfaceIdentity(const FSurfaceLayout& Layout, const FResourceSlot& Slot, int32 Quality,
                         const SurfaceIR::FPermutation& Pins, const SurfaceIR::FValues* Values)
{
	// The resource code hash still selects the original native library.
	// The material ID must distinguish graphs sharing that same resource.
	FSHA1 Hash;
	static constexpr ANSICHAR Domain[] = "UMF.SurfaceMap.1";
	Hash.Update(reinterpret_cast<const uint8*>(Domain), sizeof(Domain));
	Hash.Update(Layout.Identity.Hash, IdentityBytes);
	Hash.Update(Slot.Input.GetData(), Slot.Input.Num());
	Hash.Update(int32(Layout.Feature));
	Hash.Update(int32(Layout.Quality));
	Hash.Update(Quality);
	Hash.Update(Pins.Path);
	Hash.Update(int32(Pins.bVirtualTexturing));
	if (Values)
	{
		Hash.Update(reinterpret_cast<const uint8*>(&Values->Color), ColorBytes);
		if (Layout.Kind == SurfaceIR::EKind::Lit)
		{
			Hash.Update(reinterpret_cast<const uint8*>(&Values->Roughness), ScalarBytes);
		}
	}
	return Hash.Finalize();
}
} // namespace

bool FSurfaceLayout::Overlaps(int32 Offset, int32 Size) const
{
	const auto Touches = [Offset, Size](int32 Field, int32 Width)
	{ return Field >= 0 && Offset < Field + Width && Offset + Size > Field; };
	for (const auto& Texture : Textures)
	{
		if (Touches(Texture.Field, sizeof(int32)) || Touches(Texture.Sampler, 1))
		{
			return true;
		}
	}
	return Touches(DefaultsHeader, ArrayHeader) || Touches(ColorIndex, sizeof(uint32)) ||
	       Touches(RoughnessIndex, sizeof(uint32)) || Touches(DefaultsStart, DefaultsSize);
}

bool FSurfaceLayout::Matches(TConstArrayView<uint8> Bytes) const
{
	if (IdentityOffset < 0 || IdentityOffset > Bytes.Num() - IdentityBytes ||
	    ImageOffset < IdentityOffset + IdentityBytes || ImageSize <= 0 || ImageOffset > Bytes.Num() - ImageSize ||
	    !ValidBindings(*this))
	{
		return false;
	}
	const uint8* Image = Bytes.GetData() + ImageOffset;
	if (FMemory::Memcmp(Bytes.GetData() + IdentityOffset, Identity.Hash, IdentityBytes) != 0)
	{
		return false;
	}
	for (int32 Role = 0; Role < UE_ARRAY_COUNT(Textures); ++Role)
	{
		const auto& Texture = Textures[Role];
		const auto Sampler =
		    !Role && (SamplerMask & SurfaceIR::AtlasSampler) ? SSM_Clamp_WorldGroupSettings : SSM_FromTextureAsset;
		if (Texture.Index != INDEX_NONE &&
		    (FPlatformMemory::ReadUnaligned<int32>(Image + Texture.Field) != Texture.Index ||
		     Image[Texture.Sampler] != uint8(Sampler)))
		{
			return false;
		}
	}
	if (Kind == SurfaceIR::EKind::UnlitTexture)
	{
		return true;
	}
	return CheckDefaults(Image, *this) && CheckIndex(Image, *this, ColorIndex, ColorOffset, ColorBytes) &&
	       FPlatformMemory::ReadUnaligned<uint32>(Image - sizeof(uint32)) == uint32(ImageSize) &&
	       FMemory::Memcmp(Image + ColorOffset, &Color, ColorBytes) == 0 &&
	       (Kind != SurfaceIR::EKind::Lit || (CheckIndex(Image, *this, RoughnessIndex, RoughnessOffset, ScalarBytes) &&
	                                          FMemory::Memcmp(Image + RoughnessOffset, &Roughness, ScalarBytes) == 0));
}

void CaptureSurfaceLayout(FMaterialResource& Resource, FVariant& Variant, SurfaceIR::EKind Kind)
{
	check(IsInGameThread());
	Variant.Surface = {};
	const FMaterialShaderMap* Map = Variant.Map.GetReference();
	if (!Map || Resource.GetGameThreadShaderMap() != Map || !Map->GetContent() ||
	    Map->GetFrozenContentSize() > uint32(MAX_int32))
	{
		return;
	}
	const FUniformExpressionSet& Expressions = Map->GetUniformExpressionSet();
	if (&Resource.GetUniformExpressions() != &Expressions || Expressions.HasExternalTextureExpressions() ||
	    Expressions.GetNumTextureCollections() != 0)
	{
		return;
	}
	for (uint32 Index = 0; Index < NumMaterialTextureParameterTypes; ++Index)
	{
		const auto Type = static_cast<EMaterialTextureParameterType>(Index);
		const bool bSample = SamplesTexture(Kind) && (Type == EMaterialTextureParameterType::Standard2D ||
		                                              Type == EMaterialTextureParameterType::Virtual);
		if (!bSample && Expressions.GetNumTextures(Type) != 0)
		{
			return;
		}
	}

	const auto* Image = reinterpret_cast<const uint8*>(Map->GetContent());
	const uint32 Size = Map->GetFrozenContentSize();
	const FMaterialShaderMapId& Id = Map->GetShaderMapId();
	FSurfaceLayout Layout;
	Layout.Kind = Kind;
	Layout.ImageSize = int32(Size);
	Layout.Identity = Id.CookedShaderMapIdHash;
	Layout.Feature = Id.FeatureLevel;
	Layout.Quality = Id.QualityLevel;
	if (SamplesTexture(Kind) && !CaptureTexture(Expressions, Image, Layout))
	{
		return;
	}
	if (Kind == SurfaceIR::EKind::UnlitTexture)
	{
		if (ValidBindings(Layout))
		{
			Variant.Surface = Layout;
		}
		return;
	}

	const auto Parameters = Resource.GetUniformNumericParameterExpressions();
	if (Parameters.IsEmpty() || !CaptureDefaults(Expressions, Image, Layout))
	{
		return;
	}
	const UPTRINT Base = reinterpret_cast<UPTRINT>(Image);
	for (const FMaterialNumericParameterInfo& Parameter : Parameters)
	{
		const UPTRINT Address = reinterpret_cast<UPTRINT>(&Parameter.DefaultValueOffset);
		if (Address < Base || Address - Base > Size - sizeof(uint32) ||
		    Parameter.DefaultValueOffset >= uint32(Layout.DefaultsSize))
		{
			return;
		}
		const int32 At = Layout.DefaultsStart + int32(Parameter.DefaultValueOffset);
		if (Parameter.ParameterType == EMaterialParameterType::Vector &&
		    Parameter.ParameterInfo == FHashedMaterialParameterInfo(TEXT("Color")))
		{
			if (Layout.ColorIndex != INDEX_NONE)
			{
				return;
			}
			CaptureName(Parameter.ParameterInfo.Name, FSurfaceNamePatch::Vector, Image, Layout);
			Layout.ColorIndex = int32(Address - Base);
			Layout.ColorOffset = At;
		}
		else if (Parameter.ParameterType == EMaterialParameterType::Scalar &&
		         Parameter.ParameterInfo == FHashedMaterialParameterInfo(TEXT("Roughness")))
		{
			if (Layout.RoughnessIndex != INDEX_NONE)
			{
				return;
			}
			CaptureName(Parameter.ParameterInfo.Name, FSurfaceNamePatch::Scalar, Image, Layout);
			Layout.RoughnessIndex = int32(Address - Base);
			Layout.RoughnessOffset = At;
		}
	}
	if (!ValidBindings(Layout) || !CheckIndex(Image, Layout, Layout.ColorIndex, Layout.ColorOffset, ColorBytes))
	{
		return;
	}
	FMemory::Memcpy(&Layout.Color, Image + Layout.ColorOffset, ColorBytes);
	if (Kind == SurfaceIR::EKind::Lit)
	{
		if (!CheckIndex(Image, Layout, Layout.RoughnessIndex, Layout.RoughnessOffset, ScalarBytes))
		{
			return;
		}
		FMemory::Memcpy(&Layout.Roughness, Image + Layout.RoughnessOffset, ScalarBytes);
	}
	if (!FiniteComponents(Layout.Color) || !FMath::IsFinite(Layout.Roughness))
	{
		return;
	}
	// The same additive template can serve a direct tint and a
	// preshader that computes tint and opacity independently.
	Layout.Preshaders.Capture(Expressions, Parameters, Image, Layout);
	const bool bAtlas = (Layout.SamplerMask & SurfaceIR::AtlasSampler) != 0;
	if (bAtlas != (Layout.Preshaders.AtlasVector != INDEX_NONE))
	{
		return;
	}
	uint8 Roles = 0;
	for (int32 Role = 0; Role < SurfaceIR::TextureRoleCount; ++Role)
	{
		if (Layout.Textures[Role].Index != INDEX_NONE)
		{
			Roles |= 1u << Role;
		}
	}
	const int32 Channels = Resource.GetMaterialDomain() == MD_UI ? SurfaceIR::UIUVChannels : SurfaceIR::MaxUVChannels;
	if (Layout.Preshaders.TransformVectors[SurfaceIR::TreeControl] != INDEX_NONE)
	{
		if (Resource.GetMaterialDomain() != MD_Surface || !Map->UsesWorldPositionOffset() ||
		    Resource.IsUsedWithSkeletalMesh())
		{
			return;
		}
		Layout.SamplerMask |= SurfaceIR::TreeSampler;
	}
	if (Resource.IsUsingAlphaToCoverage())
	{
		if (Resource.GetMaterialDomain() != MD_Surface ||
		    Layout.Preshaders.TransformVectors[SurfaceIR::MaskClip] == INDEX_NONE)
		{
			return;
		}
		Layout.SamplerMask |= SurfaceIR::AlphaToCoverage;
	}
	if ((Layout.SamplerMask & (SurfaceIR::CoverageSampler | SurfaceIR::AlphaToCoverage)) &&
	    Resource.GetBlendMode() != BLEND_Masked)
	{
		return;
	}
	const uint64 Expected =
	    SurfaceIR::TransformMask(Roles, Channels, Layout.SamplerMask, Resource.GetBlendMode() == BLEND_Masked);
	uint64 Found = 0;
	for (int32 I = 0; I < SurfaceIR::TransformCount; ++I)
	{
		if (Layout.Preshaders.TransformVectors[I] != INDEX_NONE)
		{
			Found |= 1ull << I;
		}
	}
	if ((Found & (1ull << SurfaceIR::MaskClip)) && Resource.GetOpacityMaskClipValue() != 0.f)
	{
		return;
	}
	// The catalog checks lighting controls against the exact installed recipe.
	if ((Layout.SamplerMask || Found) && Expected != (Found & ~SurfaceIR::LightingControls))
	{
		return;
	}
	if (!Layout.SamplerMask && Found)
	{
		Layout.SamplerMask = SurfaceIR::TransformedSampler;
	}
	Variant.Surface = Layout;
}

namespace
{
// Serialized material names have separate table indices and internal
// numbers. A new display string never replaces a host pool entry.
struct FSurfaceNamePool
{
	TArray<const FProgram*, TInlineAllocator<EMaterialQualityLevel::Num + 1>> Hosts;
	TArray<FNameEntryId, TInlineAllocator<FSurfaceNamePatch::RoleCount>> Added;
	int32 Total = 0;

	// Finish collecting native tables before allocating custom names.
	// The UE reader resolves each FName by its stored table position.
	int32 Include(const FProgram& Host)
	{
		if (Host.NameCount <= 0 || Host.NameCount > MaxShaderNames || Host.NameEnd < 8 ||
		    Host.NameEnd > Host.Stream.Num() - 4 || !Added.IsEmpty() ||
		    FPlatformMemory::ReadUnaligned<int32>(Host.Stream.GetData() + 4) != Host.NameCount)
		{
			return INDEX_NONE;
		}
		int32 Base = 0;
		for (const auto* Other : Hosts)
		{
			if (Other == &Host ||
			    (Other->NameEnd == Host.NameEnd && Other->NameCount == Host.NameCount &&
			     FMemory::Memcmp(Other->Stream.GetData() + 8, Host.Stream.GetData() + 8, Host.NameEnd - 8) == 0))
			{
				return Base;
			}
			Base += Other->NameCount;
		}
		if (Host.NameCount > MaxShaderNames - Total)
		{
			return INDEX_NONE;
		}
		Hosts.Add(&Host);
		Total += Host.NameCount;
		return Base;
	}

	bool Add(const FString& Spelling, FShaderNameToken& Token)
	{
		// The portable reader has already matched this spelling to
		// its global entry in the material's expression cache.
		if (Spelling.IsEmpty() || Spelling.Len() >= NAME_SIZE || FCString::Strlen(*Spelling) != Spelling.Len())
		{
			return false;
		}
		const FName Name(*Spelling);
		if (Name.IsNone() || Name == NAME_SelectionColor || Name.GetNumber() < 0 ||
		    !Name.ToString().Equals(Spelling, ESearchCase::IgnoreCase))
		{
			return false;
		}
		Token.Index = Total + Added.AddUnique(Name.GetDisplayIndex());
		Token.Number = Name.GetNumber();
		return Total + Added.Num() <= MaxShaderNames;
	}

	void Write(FMemoryWriter& Writer) const
	{
		int32 Count = Total + Added.Num();
		Writer << Count;
		for (const auto* Host : Hosts)
		{
			Writer.Serialize(const_cast<uint8*>(Host->Stream.GetData()) + 8, Host->NameEnd - 8);
		}
		for (const FNameEntryId Entry : Added)
		{
			FName::GetEntry(Entry)->Write(Writer);
		}
	}
};

// All maps share one serialized name pool. Each quality owns the
// indices of its chosen texture parameters and physical references.
struct FSurfaceNames
{
	FShaderNameToken Tokens[FSurfaceNamePatch::RoleCount];
	TStaticArray<int32, SurfaceIR::TextureRoleCount> TextureIndices{InPlace, INDEX_NONE};
	TArray<FShaderNameToken> Numeric;

	bool HasEdits() const
	{
		for (const auto& Token : Tokens)
		{
			if (Token.Index != INDEX_NONE)
			{
				return true;
			}
		}
		return !Numeric.IsEmpty();
	}

	bool Prepare(const SurfaceIR::FProgram& Surface, const SurfaceIR::FPermutation& Pins, FSurfaceNamePool& Pool)
	{
		for (const auto& Input : Surface.NumericInputs)
		{
			if (!Pool.Add(Input.Name, Numeric.AddDefaulted_GetRef()))
			{
				return false;
			}
		}
		const FString* Requested[] = {
		    &Surface.ColorParameter, &Surface.RoughnessParameter, &Surface.TextureParameter,  &Surface.Normal.Parameter,
		    &Surface.ORM.Parameter,  &Surface.Coverage.Parameter, &Surface.Emission.Parameter};
		static_assert(UE_ARRAY_COUNT(Requested) == FSurfaceNamePatch::RoleCount);
		if (SamplesTexture(Surface.Kind))
		{
			for (int32 Role = 0; Role < SurfaceIR::TextureRoleCount; ++Role)
			{
				const auto Binding = Surface.SelectTexture(Role, Pins);
				Requested[FSurfaceNamePatch::Sample + Role] = &Binding.Parameter;
				TextureIndices[Role] = Binding.Index;
			}
		}
		const TCHAR* const Original[] = {
		    TEXT("Color"),       TEXT("Roughness"), FSurfaceNamePatch::SampleName(Surface.Kind),
		    TEXT("UMF_Normal"),  TEXT("UMF_Masks"), TEXT("UMF_Coverage"),
		    TEXT("UMF_Emission")};
		const bool bAdditive = Surface.Kind == SurfaceIR::EKind::AdditiveTexture;
		if (bAdditive)
		{
			// An unnamed input keeps its native binding. Compare full names so
			// different numbers can share a single added display string.
			const FStringView Tint(Surface.ColorParameter.IsEmpty() ? Original[FSurfaceNamePatch::Vector]
			                                                        : *Surface.ColorParameter);
			const FString& Parameter = *Requested[FSurfaceNamePatch::Sample];
			const FStringView Sample(Parameter.IsEmpty() ? Original[FSurfaceNamePatch::Sample] : *Parameter);
			if (Tint.Equals(Sample, ESearchCase::IgnoreCase) ||
			    Surface.NumericInputs.ContainsByPredicate(
			        [Sample](const SurfaceIR::FNumericInput& Input)
			        { return Sample.Equals(FStringView(Input.Name), ESearchCase::IgnoreCase); }))
			{
				return false;
			}
		}
		for (int32 Role = 0; Role < FSurfaceNamePatch::RoleCount; ++Role)
		{
			const FString& Spelling = *Requested[Role];
			if (Spelling.IsEmpty() || Spelling.Equals(Original[Role], ESearchCase::IgnoreCase))
			{
				continue;
			}
			if (!Pool.Add(Spelling, Tokens[Role]))
			{
				return false;
			}
		}
		return true;
	}
};

// Changes to a resource are ordered by original group position. All
// offsets here are relative to the original end of the frozen image.
struct FSurfaceEdits
{
	static constexpr int32 Header = 3 * sizeof(int32);
	int32 Roles[FSurfaceNamePatch::RoleCount]{};
	int32 Num = 0;
	int32 Splits = 0;
	FPreshaderImage Preshaders;

	int32 Growth() const
	{
		return Header * Splits + (Header + 4) * Preshaders.Numeric.Num();
	}

	// The additive program replaces the complete color read with RGBA
	// arithmetic. Its ordinal must still refer to the captured vector.
	// The texture remains in the original image at its own patch site.
	static bool ValidAdditiveTable(const FSurfaceLayout& Layout)
	{
		const auto& Table = Layout.Preshaders;
		const auto& Tint = Layout.Names[FSurfaceNamePatch::Vector];
		constexpr int32 Stride = sizeof(FMaterialNumericParameterInfo);
		if (!Table.InputNames.IsValidIndex(Table.Vector) || Table.Scalar != INDEX_NONE || Table.NumericStart < 0 ||
		    Table.NumericHeader < 0 || Table.NameField < 0 || Table.NameField > Stride - int32(sizeof(FScriptName)) ||
		    Table.NumericStart + Table.Vector * Stride + Table.NameField != Tint.Field ||
		    Table.InputNames[Table.Vector].Index != Tint.NameIndex || Table.InputNames[Table.Vector].Number != 0)
		{
			return false;
		}
		// PrepareNumericInputs validated the original table bounds.
		// No redirected array may absorb a sample field or its index.
		const int32 TableEnd = Table.NumericStart + Table.Parameters * Stride;
		const auto Independent = [&](int32 Offset, int32 Size)
		{
			return (Offset >= TableEnd || Offset + Size <= Table.NumericStart) &&
			       (Offset >= Table.NumericHeader + ArrayHeader || Offset + Size <= Table.NumericHeader) &&
			       !Table.Overlaps(Offset, Size);
		};
		for (int32 I = 0; I < UE_ARRAY_COUNT(Layout.Textures); ++I)
		{
			const auto& Texture = Layout.Textures[I];
			if (Texture.Index != INDEX_NONE &&
			    (!Independent(Layout.Names[FSurfaceNamePatch::Sample + I].Field, sizeof(FScriptName)) ||
			     !Independent(Texture.Field, Texture.Sampler - Texture.Field + 1)))
			{
				return false;
			}
		}
		return true;
	}

	bool Prepare(const FSurfaceLayout& Layout, const FSurfaceNames& Names, const FProgram& Host)
	{
		if (SurfaceIR::UsesTint(Layout.Kind) &&
		    (!Layout.bCanRename || Layout.Names[FSurfaceNamePatch::Vector].Group == INDEX_NONE ||
		     (SamplesTexture(Layout.Kind) && Layout.Names[FSurfaceNamePatch::Sample].Group == INDEX_NONE)))
		{
			// Every active global input must resolve to the captured field.
			return false;
		}
		for (int32 I = 0; I < UE_ARRAY_COUNT(Layout.Textures); ++I)
		{
			if ((Names.TextureIndices[I] == INDEX_NONE) != (Layout.Textures[I].Index == INDEX_NONE) ||
			    (I && Layout.Textures[I].Index != INDEX_NONE &&
			     Layout.Names[FSurfaceNamePatch::Sample + I].Group == INDEX_NONE))
			{
				return false;
			}
		}
		if (!Names.HasEdits())
		{
			return true;
		}
		const int32 End = Layout.ImageOffset + Layout.ImageSize;
		const int32 Length = Layout.Start + Layout.Length - End;
		const uint8* Tail = Host.Stream.GetData() + End;
		const int32 CountAt = Layout.ScriptCountOffset;
		const int32 ScriptEnd = Layout.ScriptEndOffset;
		if (CountAt < 0 || CountAt > Length - 8 || ScriptEnd < CountAt + 8 || ScriptEnd > Length ||
		    Layout.ScriptCount <= 0 || Layout.ScriptCount > (ScriptEnd - CountAt - 8) / (Header + 4) ||
		    FPlatformMemory::ReadUnaligned<int32>(Tail + CountAt) != Layout.ScriptCount)
		{
			return false;
		}
		if (!Names.Numeric.IsEmpty())
		{
			const auto& Original = Layout.Preshaders.InputNames;
			if (Original.Num() != Layout.Preshaders.Parameters ||
			    Preshaders.Numeric.Num() != Original.Num() + Names.Numeric.Num() ||
			    (SurfaceIR::UsesTint(Layout.Kind) && !ValidAdditiveTable(Layout)))
			{
				return false;
			}
			for (const FShaderNameToken& Name : Original)
			{
				if (Name.Index < 0 || Name.Index >= Host.NameCount || Name.Number < 0)
				{
					return false;
				}
			}
		}
		// Apply any renames in the original script groups first. Extra
		// patch groups for the relocated table follow the last group.
		for (int32 Role = 0; Role < FSurfaceNamePatch::RoleCount; ++Role)
		{
			if (Names.Tokens[Role].Index == INDEX_NONE)
			{
				continue;
			}
			const FSurfaceNamePatch& Input = Layout.Names[Role];
			if (!Layout.bCanRename || Input.Field < 0 || Input.Field > Layout.ImageSize - int32(sizeof(FScriptName)) ||
			    Input.Group < CountAt + 8 || Input.Group > ScriptEnd - Header || Input.Count <= 0 ||
			    Input.Count > (ScriptEnd - Input.Group - Header) / 4 || Input.NameIndex < 0 ||
			    Input.NameIndex >= Host.NameCount || Input.Member < Input.Group + Header ||
			    Input.Member >= Input.Group + Header + 4 * Input.Count || (Input.Member - Input.Group) % 4 != 0)
			{
				return false;
			}
			const uint8* Group = Tail + Input.Group;
			if (FPlatformMemory::ReadUnaligned<int32>(Group) != Input.NameIndex ||
			    FPlatformMemory::ReadUnaligned<int32>(Group + 4) != 0 ||
			    FPlatformMemory::ReadUnaligned<int32>(Group + 8) != Input.Count ||
			    FPlatformMemory::ReadUnaligned<int32>(Tail + Input.Member) != Input.Field)
			{
				return false;
			}
			int32 Position = Num++;
			while (Position && Layout.Names[Roles[Position - 1]].Group > Input.Group)
			{
				Roles[Position] = Roles[Position - 1];
				--Position;
			}
			Roles[Position] = Role;
			Splits += Input.Count > 1 ? 1 : 0;
		}
		// A pair of distinct template parameters cannot own the same
		// name group. Never apply two edits to overlapping bytes.
		int32 Previous = CountAt + 8;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const auto& Input = Layout.Names[Roles[Index]];
			if (Input.Group < Previous)
			{
				return false;
			}
			Previous = Input.Group + Header + 4 * Input.Count;
		}
		return (Num > 0 || !Preshaders.Numeric.IsEmpty()) && Num <= Layout.ScriptCount &&
		       int64(Layout.ScriptCount) + Splits + Preshaders.Numeric.Num() <= MAX_int32;
	}

	void WriteTail(FMemoryWriter& Writer, const FSurfaceLayout& Layout, const FSurfaceNames& Names,
	               TConstArrayView<uint8> Source, int32 UniformEnd, int32 NameBase) const
	{
		auto Copy = [&](int32 Start, int32 End)
		{
			if (Start < End)
			{
				Writer.Serialize(const_cast<uint8*>(Source.GetData()) + Start, End - Start);
			}
		};
		int32 Cursor = 0;
		if (Splits || !Preshaders.Numeric.IsEmpty())
		{
			Copy(0, Layout.ScriptCountOffset);
			int32 NewCount = Layout.ScriptCount + Splits + Preshaders.Numeric.Num();
			Writer << NewCount;
			Cursor = Layout.ScriptCountOffset + 4;
		}
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const int32 Role = Roles[Index];
			const FSurfaceNamePatch& Input = Layout.Names[Role];
			const int32 End = Input.Group + Header + 4 * Input.Count;
			Copy(Cursor, Input.Group);
			if (Input.Count > 1)
			{
				// Keep every unrelated field in its original group and
				// emit a new single-member group for this binding.
				Copy(Input.Group, Input.Group + 8);
				int32 Remaining = Input.Count - 1;
				Writer << Remaining;
				Copy(Input.Group + Header, Input.Member);
				Copy(Input.Member + 4, End);
			}
			FShaderNameToken Name = Names.Tokens[Role];
			int32 One = 1;
			Writer << Name.Index << Name.Number << One;
			Copy(Input.Member, Input.Member + 4);
			Cursor = End;
		}
		if (!Preshaders.Numeric.IsEmpty())
		{
			// Keep all old patch sites intact. The second table has
			// separate name fields after the relocated default values.
			Copy(Cursor, Layout.ScriptEndOffset);
			const auto& Original = Layout.Preshaders.InputNames;
			const int32 Base = Align(UniformEnd, 16) + Layout.Preshaders.NameField;
			for (int32 Index = 0; Index < Preshaders.Numeric.Num(); ++Index)
			{
				FShaderNameToken Name =
				    Index < Original.Num() ? Original[Index] : Names.Numeric[Index - Original.Num()];
				if (Index < Original.Num())
				{
					Name.Index += NameBase;
				}
				int32 One = 1;
				int32 Offset = Base + Index * int32(sizeof(FMaterialNumericParameterInfo));
				Writer << Name.Index << Name.Number << One << Offset;
			}
			Cursor = Layout.ScriptEndOffset;
		}
		Copy(Cursor, Source.Num());
	}
};

int64 ExtraBytes(const FSurfaceLayout& Layout, const FPreshaderImage& Preshaders)
{
	if (Layout.Kind == SurfaceIR::EKind::UnlitTexture)
	{
		return 0;
	}
	const int32 Extra = Preshaders.Numeric.IsEmpty()
	                        ? ColorBytes + (Layout.Kind == SurfaceIR::EKind::Lit ? ScalarBytes : 0)
	                        : Preshaders.Defaults.Num();
	return Align(int64(Layout.ImageSize), 16) - Layout.ImageSize + Layout.DefaultsSize + Extra;
}

// Only name indices authenticated by ReadImage and MatchCode belong to
// the host table. Leave internal numbers, patch targets and code intact.
bool RebaseNames(TArrayView<uint8> Tail, TConstArrayView<int32> Offsets, int32 Base, int32 Count)
{
	if (Offsets.IsEmpty() || Base <= 0 || Count <= 0 || Base > MaxShaderNames - Count)
	{
		return false;
	}
	int32 Next = 0;
	for (const int32 At : Offsets)
	{
		if (At < Next || At > Tail.Num() - 8)
		{
			return false;
		}
		int32 Index = FPlatformMemory::ReadUnaligned<int32>(Tail.GetData() + At);
		const int32 Number = FPlatformMemory::ReadUnaligned<int32>(Tail.GetData() + At + 4);
		if (Index < 0 || Index >= Count || Number < 0)
		{
			return false;
		}
		Index += Base;
		FMemory::Memcpy(Tail.GetData() + At, &Index, sizeof(Index));
		Next = At + 8;
	}
	return true;
}

// Preserve every original offset and append a private uniform buffer
// inside the copied frozen image. Only the fields supplied by UE's
// native layout and its numeric parameter table are redirected.
bool WriteMap(FMemoryWriter& Writer, TArray<uint8>& Bytes, const FProgram& Host, int32 NameBase,
              const FSurfaceLayout& Layout, int32 Quality, const FSHAHash& Id, const SurfaceIR::FValues& Values,
              const FSurfaceNames& Names, const FSurfaceEdits& Edits)
{
	const TConstArrayView<uint8> Source = Host.Stream;
	const int32 At = int32(Writer.Tell());
	const int32 End = Layout.ImageOffset + Layout.ImageSize;
	const int32 Defaults = int32(ExtraBytes(Layout, Edits.Preshaders));
	const int32 UniformEnd = Layout.ImageSize + Defaults;
	const int32 ProgramBytes = int32(Edits.Preshaders.Growth(UniformEnd));
	const int32 Added = Defaults + ProgramBytes;
	Writer.Serialize(const_cast<uint8*>(Source.GetData()) + Layout.Start, End - Layout.Start);
	if (Added)
	{
		const int32 Pad = Align(Layout.ImageSize, 16) - Layout.ImageSize;
		uint8 Padding[16]{};
		Writer.Serialize(Padding, Pad);
		Writer.Serialize(const_cast<uint8*>(Source.GetData()) + Layout.ImageOffset + Layout.DefaultsStart,
		                 Layout.DefaultsSize);
		const auto& Inputs = Edits.Preshaders.Defaults;
		if (!Inputs.IsEmpty())
		{
			Writer.Serialize(const_cast<uint8*>(Inputs.GetData()), Inputs.Num());
		}
		else
		{
			FLinearColor Color = Values.Color;
			Writer.Serialize(&Color, ColorBytes);
			if (Layout.Kind == SurfaceIR::EKind::Lit)
			{
				float Roughness = Values.Roughness;
				Writer << Roughness;
			}
		}
	}
	if (ProgramBytes)
	{
		Bytes.AddZeroed(ProgramBytes);
		Writer.Seek(Bytes.Num());
	}
	const auto Tail = Source.Slice(End, Layout.Start + Layout.Length - End);
	if (NameBase)
	{
		// The last token is the platform. Do not copy inline shader code
		// into the temporary patch buffer.
		if (Layout.NameOffsets.IsEmpty() || Layout.NameOffsets.Last() < 0 || Layout.NameOffsets.Last() > Tail.Num() - 8)
		{
			return false;
		}
		TArray<uint8> Patched;
		Patched.Append(Tail.GetData(), Layout.NameOffsets.Last() + 8);
		if (!RebaseNames(Patched, Layout.NameOffsets, NameBase, Host.NameCount))
		{
			return false;
		}
		Edits.WriteTail(Writer, Layout, Names, Patched, UniformEnd, NameBase);
		Writer.Serialize(const_cast<uint8*>(Tail.GetData()) + Patched.Num(), Tail.Num() - Patched.Num());
	}
	else
	{
		Edits.WriteTail(Writer, Layout, Names, Tail, UniformEnd, NameBase);
	}
	if (Writer.IsError() || Bytes.Num() != At + Layout.Length + Added + Edits.Growth())
	{
		return false;
	}
	uint8* Stream = Bytes.GetData() + At;
	for (int32 I = 0; I < UE_ARRAY_COUNT(Layout.Textures); ++I)
	{
		const auto& Texture = Layout.Textures[I];
		if (Texture.Index != INDEX_NONE && Texture.Index != Names.TextureIndices[I])
		{
			FMemory::Memcpy(Stream + (Layout.ImageOffset - Layout.Start) + Texture.Field, &Names.TextureIndices[I],
			                sizeof(int32));
		}
	}
	if (Added)
	{
		uint8* Image = Stream + (Layout.ImageOffset - Layout.Start);
		uint8* Header = Image + Layout.DefaultsHeader;
		const int32 NewSize = Layout.ImageSize + Added;
		const int32 NewStart = Align(Layout.ImageSize, 16);
		const int32 NewCount = UniformEnd - NewStart;
		Edits.Preshaders.Write(Image, UniformEnd, Layout.Preshaders);
		FFrozenMemoryImagePtr Pointer;
		FMemory::Memcpy(&Pointer, Header, sizeof(Pointer));
		Pointer.SetOffsetFromThis(int64(NewStart) - Layout.DefaultsHeader);
		FMemory::Memcpy(Header, &Pointer, sizeof(Pointer));
		FMemory::Memcpy(Header + sizeof(Pointer), &NewCount, sizeof(NewCount));
		FMemory::Memcpy(Header + sizeof(Pointer) + sizeof(NewCount), &NewCount, sizeof(NewCount));
		FMemory::Memcpy(Image - sizeof(NewSize), &NewSize, sizeof(NewSize));
		if (Edits.Preshaders.Numeric.IsEmpty())
		{
			FMemory::Memcpy(Image + Layout.ColorIndex, &Layout.DefaultsSize, sizeof(int32));
			if (Layout.Kind == SurfaceIR::EKind::Lit)
			{
				const int32 Roughness = Layout.DefaultsSize + ColorBytes;
				FMemory::Memcpy(Image + Layout.RoughnessIndex, &Roughness, sizeof(Roughness));
			}
		}
		Stream[Layout.QualityOffset - Layout.Start] = uint8(Quality);
	}
	FMemory::Memcpy(Stream + (Layout.IdentityOffset - Layout.Start), Id.Hash, IdentityBytes);
	return true;
}
} // namespace

bool SpecializeSurface(TConstArrayView<const FProgram*> Templates, const SurfaceIR::FProgram& Surface,
                       const FResourceSlot& Slot, const SurfaceIR::FTarget& Target, int32 QualityLevel,
                       TArray<uint8>& Out, FString& Error)
{
	const bool bTextureOnly = Surface.Kind == SurfaceIR::EKind::UnlitTexture;
	const bool bAdditive = SurfaceIR::UsesTint(Surface.Kind);
	const bool bExpression = !Surface.NumericInputs.IsEmpty() || Surface.HasTransforms();
	static_assert(EMaterialQualityLevel::Num == 4);
	constexpr int32 Universal = EMaterialQualityLevel::Num;
	if (Templates.Num() != Universal + 1 || !Templates[Universal] || Templates[Universal]->Stream.Num() < 4 ||
	    !SurfaceIR::IsSurface(Slot) || !Slot.Dependencies.IsEmpty() ||
	    SamplesTexture(Surface.Kind) != !Surface.TexturePath.IsEmpty() ||
	    (bTextureOnly && (bExpression || !Surface.Nodes.IsEmpty())) ||
	    (bAdditive && (Surface.Roughness != INDEX_NONE || !Surface.RoughnessParameter.IsEmpty())))
	{
		Error = TEXT("Missing authenticated surface template or incompatible material bindings.");
		return false;
	}
	const auto& Source = Templates[Universal]->Stream;
	const FSurfaceLayout* Maps[Universal + 1]{};
	const FSurfaceLayout* UniversalMaps[Universal + 1]{};
	FSurfaceNamePool Pool;
	FSurfaceNames Names[Universal + 1];
	int32 Bases[Universal + 1]{};

	// Inspect each authenticated owner once. A missing quality can
	// inherit only its own owner's universal map and sampler table.
	for (int32 Level = 0; Level <= Universal; ++Level)
	{
		const FProgram* Host = Templates[Level];
		if (!Host || !Host->bBaseMaterial || Host->Variants.IsEmpty() || Host->Bindings.IsEmpty() ||
		    Host->Stream.Num() < 4 || Host->NameEnd < 8 || Host->NameEnd > Host->Stream.Num() - 4 ||
		    FMemory::Memcmp(Host->Stream.GetData() + Host->Stream.Num() - 4, Source.GetData() + Source.Num() - 4, 4))
		{
			Error = TEXT("Invalid surface shader owner or inconsistent material flags.");
			return false;
		}
		if (Templates.Left(Level).Contains(Host))
		{
			continue;
		}
		const FSurfaceLayout* ByQuality[Universal + 1]{};
		int32 PreviousEnd = Host->NameEnd;
		for (const FVariant& Variant : Host->Variants)
		{
			const FSurfaceLayout& Layout = Variant.Surface;
			if (Layout.Kind != Surface.Kind || Layout.Start < PreviousEnd || Layout.Length <= 0 ||
			    Layout.Length > Host->Stream.Num() - 4 - Layout.Start || Layout.QualityOffset < Layout.Start ||
			    Layout.IdentityOffset <= Layout.QualityOffset || Layout.Identity == FSHAHash() ||
			    Layout.Feature >= ERHIFeatureLevel::Num || Layout.Quality > Universal || ByQuality[Layout.Quality] ||
			    !Layout.Matches(Host->Stream) || Layout.ImageOffset + Layout.ImageSize > Layout.Start + Layout.Length ||
			    Host->Stream[Layout.QualityOffset] != uint8(Layout.Quality))
			{
				Error = TEXT("The cooked shader map does not match the surface binding layout.");
				return false;
			}
			FString NativeFeature;
			GetFeatureLevelName(Layout.Feature, NativeFeature);
			if (!Target.FeatureLevel.Equals(NativeFeature))
			{
				Error = TEXT("The surface shader feature level is unavailable.");
				return false;
			}
			ByQuality[Layout.Quality] = &Layout;
			PreviousEnd = Layout.Start + Layout.Length;
		}
		for (int32 Index = Level; Index <= Universal; ++Index)
		{
			if (Templates[Index] == Host)
			{
				Maps[Index] = ByQuality[Index];
				UniversalMaps[Index] = ByQuality[Universal];
			}
		}
	}
	if (QualityLevel < 0 || QualityLevel >= Universal || (!Maps[QualityLevel] && !UniversalMaps[QualityLevel]))
	{
		Error = TEXT("No surface shader is available for the active material quality.");
		return false;
	}

	const auto UniversalPins = Target.Permutation(Universal);
	for (int32 Level = 0; Level <= Universal; ++Level)
	{
		const auto Pins = Target.Permutation(Level);
		if (Level != Universal && !Maps[Level])
		{
			// A texture-only quality switch may leave no numeric switch.
			bool bDistinct = Templates[Level] != Templates[Universal];
			for (const auto& Route : Surface.Routes)
			{
				bDistinct |= Route.Choice.At(Pins) != Route.Choice.At(UniversalPins);
			}
			for (const auto& Node : Surface.Nodes)
			{
				bDistinct |=
				    Node.Op == SurfaceIR::EOperation::Quality && SurfaceIR::SelectInput(Node, Pins) != Node.Inputs[0];
			}
			if (bDistinct)
			{
				Maps[Level] = UniversalMaps[Level];
				if (!Maps[Level] && Templates[Level] != Templates[Universal])
				{
					Error = TEXT("The requested quality has no matching host sampler table.");
					return false;
				}
			}
		}
		if (Maps[Level])
		{
			Bases[Level] = Pool.Include(*Templates[Level]);
			if (Bases[Level] == INDEX_NONE || Maps[Level]->SamplerMask != Surface.SamplerMask(Pins))
			{
				Error = TEXT("Invalid name or sampler table for the selected material quality.");
				return false;
			}
		}
	}
	FSurfaceEdits Edits[Universal + 1];
	TArray<FMaterialResourceLocOnDisk> Locations;
	int32 BodySize = 0;
	for (int32 Level = 0; Level <= Universal; ++Level)
	{
		if (const FSurfaceLayout* Layout = Maps[Level])
		{
			const FProgram& Host = *Templates[Level];
			if (!Names[Level].Prepare(Surface, Target.Permutation(Level), Pool))
			{
				Error = TEXT("Invalid surface material name table.");
				return false;
			}
			FPreshaderImage& Preshaders = Edits[Level].Preshaders;
			if (bExpression && !Preshaders.Prepare(Surface, Target, Level, *Layout,
			                                       Host.Stream.GetData() + Layout->ImageOffset, Error))
			{
				return false;
			}
			if (!Edits[Level].Prepare(*Layout, Names[Level], Host))
			{
				Error = TEXT("The installed shader lacks an unambiguous parameter name relocation.");
				return false;
			}
			const int64 Defaults = ExtraBytes(*Layout, Preshaders);
			const int64 Length =
			    Layout->Length + Defaults + Edits[Level].Growth() + Preshaders.Growth(Layout->ImageSize + Defaults);
			if (Length > MaxSectionSize - BodySize)
			{
				Error = TEXT("Surface permutations exceed the material stream budget.");
				return false;
			}
			Locations.Add(FMaterialResourceLocOnDisk{uint32(BodySize), uint8(Layout->Feature), uint8(Level)});
			BodySize += int32(Length);
		}
	}
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, true);
	int32 Count = Locations.Num();
	Writer << Count;
	Pool.Write(Writer);
	Writer << Locations << BodySize;
	const int32 TailSize = Surface.bStaticInstance ? 0 : 4;
	if (Writer.IsError() || Writer.Tell() > MaxSectionSize - BodySize - TailSize)
	{
		Error = TEXT("Surface resource table exceeds the native package budget.");
		return false;
	}
	for (const FMaterialResourceLocOnDisk& Location : Locations)
	{
		const int32 Quality = Location.QualityLevel;
		const FSurfaceLayout& Layout = *Maps[Quality];
		SurfaceIR::FValues Values;
		if (!bTextureOnly)
		{
			if (!SurfaceIR::Evaluate(Surface, Target, Quality, Values, Error))
			{
				return false;
			}
			if (!FiniteComponents(Values.Color) || !FMath::IsFinite(Values.Roughness))
			{
				Error = TEXT("The surface shader produced a non-finite default value.");
				return false;
			}
		}
		const FSHAHash Id =
		    SurfaceIdentity(Layout, Slot, Quality, Target.Permutation(Quality), bTextureOnly ? nullptr : &Values);
		if (Id == FSHAHash() || Id == Layout.Identity)
		{
			Error = TEXT("The specialized material map has no distinct cooked identity.");
			return false;
		}
		if (!WriteMap(Writer, Bytes, *Templates[Quality], Bases[Quality], Layout, Quality, Id, Values, Names[Quality],
		              Edits[Quality]))
		{
			Error = TEXT("Unable to copy the native surface resource.");
			return false;
		}
	}
	// Only UMaterial serializes bForceNaniteUsage after the inline maps.
	// UMaterialInstanceConstant ends at the last map.
	if (TailSize)
	{
		Writer.Serialize(const_cast<uint8*>(Source.GetData()) + Source.Num() - TailSize, TailSize);
	}
	if (Writer.IsError())
	{
		Error = TEXT("Unable to finalize the native surface flags.");
		return false;
	}
	Out = MoveTemp(Bytes);
	return true;
}
} // namespace ModContent::MaterialMaps
