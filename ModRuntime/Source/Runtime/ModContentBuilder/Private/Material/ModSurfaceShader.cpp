// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceShader.cpp
 * @brief Specializes the host surface shader's native numeric defaults.
 * @details Only validated target offsets are used. The executable shader,
 * resource table and frozen image relocations remain those of the host.
 */
#include "ModMaterialShaderMap.h"

#include "Material/ModSurfaceProgram.h"
#include "ModPortableContent.h"
#include "RHIStrings.h"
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

bool ValidDefaults(const FSurfaceLayout& Layout)
{
	return Layout.ColorOffset >= 0 && Layout.ColorOffset <= Layout.ImageSize - ColorBytes &&
	       Layout.RoughnessOffset >= 0 && Layout.RoughnessOffset <= Layout.ImageSize - ScalarBytes &&
	       (Layout.ColorOffset + ColorBytes <= Layout.RoughnessOffset ||
	        Layout.RoughnessOffset + ScalarBytes <= Layout.ColorOffset);
}

FSHAHash SurfaceIdentity(const FSurfaceLayout& Layout, const FResourceSlot& Slot, int32 Quality,
                         const SurfaceIR::FValues& Values)
{
	// The resource code hash still selects the original native library.
	// The material ID must distinguish graphs sharing that same resource.
	FSHA1 Hash;
	static constexpr ANSICHAR Domain[] = "UMF.SurfaceMap.1";
	Hash.Update(reinterpret_cast<const uint8*>(Domain), sizeof(Domain));
	Hash.Update(Layout.Identity.Hash, IdentityBytes);
	Hash.Update(Slot.Version);
	Hash.Update(Slot.Input.GetData(), Slot.Input.Num());
	Hash.Update(int32(Layout.Feature));
	Hash.Update(int32(Layout.Quality));
	Hash.Update(Quality);
	Hash.Update(reinterpret_cast<const uint8*>(&Values.Color), ColorBytes);
	Hash.Update(reinterpret_cast<const uint8*>(&Values.Roughness), ScalarBytes);
	return Hash.Finalize();
}
} // namespace

bool FSurfaceLayout::Overlaps(int32 Offset, int32 Size) const
{
	return (Offset < ColorOffset + ColorBytes && Offset + Size > ColorOffset) ||
	       (Offset < RoughnessOffset + ScalarBytes && Offset + Size > RoughnessOffset);
}

bool FSurfaceLayout::Matches(TConstArrayView<uint8> Bytes) const
{
	if (IdentityOffset < 0 || IdentityOffset > Bytes.Num() - IdentityBytes ||
	    ImageOffset < IdentityOffset + IdentityBytes || ImageSize <= 0 || ImageOffset > Bytes.Num() - ImageSize ||
	    !ValidDefaults(*this))
	{
		return false;
	}
	const uint8* Image = Bytes.GetData() + ImageOffset;
	return FMemory::Memcmp(Bytes.GetData() + IdentityOffset, Identity.Hash, IdentityBytes) == 0 &&
	       FMemory::Memcmp(Image + ColorOffset, &Color, ColorBytes) == 0 &&
	       FMemory::Memcmp(Image + RoughnessOffset, &Roughness, ScalarBytes) == 0;
}

void CaptureSurfaceLayout(FMaterialResource& Resource, FVariant& Variant)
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
	const auto Parameters = Resource.GetUniformNumericParameterExpressions();
	if (Parameters.Num() < 2 || &Resource.GetUniformExpressions() != &Expressions)
	{
		return;
	}

	// The records are obtained from the retained engine map. Establish
	// the bounds of the defaults relative to its contiguous allocation
	// before dereferencing either value.
	const auto* Image = reinterpret_cast<const uint8*>(Map->GetContent());
	const UPTRINT Base = reinterpret_cast<UPTRINT>(Image);
	const UPTRINT Data = reinterpret_cast<UPTRINT>(Expressions.GetDefaultParameterData(0));
	const uint32 Size = Map->GetFrozenContentSize();
	if (Data < Base || Data - Base >= Size)
	{
		return;
	}
	const uint32 Start = uint32(Data - Base);
	// UE can add renderer-owned uniforms to a material. Locate the two
	// graph inputs by name and keep all unrelated values isolated.
	TArray<TPair<int32, int32>, TInlineAllocator<4>> OtherRanges;
	FSurfaceLayout Layout;
	Layout.ImageSize = int32(Size);
	for (const FMaterialNumericParameterInfo& Parameter : Parameters)
	{
		if (Parameter.DefaultValueOffset >= Size - Start)
		{
			return;
		}
		const int32 At = int32(Start + Parameter.DefaultValueOffset);
		if (Parameter.ParameterType == EMaterialParameterType::Vector &&
		    Parameter.ParameterInfo == FHashedMaterialParameterInfo(TEXT("Color")))
		{
			if (Layout.ColorOffset != INDEX_NONE)
			{
				return;
			}
			Layout.ColorOffset = At;
		}
		else if (Parameter.ParameterType == EMaterialParameterType::Scalar &&
		         Parameter.ParameterInfo == FHashedMaterialParameterInfo(TEXT("Roughness")))
		{
			if (Layout.RoughnessOffset != INDEX_NONE)
			{
				return;
			}
			Layout.RoughnessOffset = At;
		}
		else
		{
			const bool bVector = Parameter.ParameterType == EMaterialParameterType::Vector;
			const int32 Width = bVector ? ColorBytes : ScalarBytes;
			if ((!bVector && Parameter.ParameterType != EMaterialParameterType::Scalar) ||
			    At > Layout.ImageSize - Width)
			{
				return;
			}
			OtherRanges.Emplace(At, Width);
		}
	}
	if (!ValidDefaults(Layout) ||
	    OtherRanges.ContainsByPredicate([&](const auto& Range) { return Layout.Overlaps(Range.Key, Range.Value); }))
	{
		return;
	}
	FMemory::Memcpy(&Layout.Color, Image + Layout.ColorOffset, ColorBytes);
	FMemory::Memcpy(&Layout.Roughness, Image + Layout.RoughnessOffset, ScalarBytes);
	if (!FiniteComponents(Layout.Color) || !FMath::IsFinite(Layout.Roughness))
	{
		return;
	}
	const FMaterialShaderMapId& Id = Map->GetShaderMapId();
	Layout.Identity = Id.CookedShaderMapIdHash;
	Layout.Feature = Id.FeatureLevel;
	Layout.Quality = Id.QualityLevel;
	Variant.Surface = Layout;
}

bool SpecializeSurface(const FProgram& TemplateProgram, const SurfaceIR::FProgram& Surface, const FResourceSlot& Slot,
                       FStringView FeatureLevel, int32 QualityLevel, TArray<uint8>& Out, FString& Error)
{
	if (!TemplateProgram.bBaseMaterial || TemplateProgram.Variants.IsEmpty() || TemplateProgram.Stream.IsEmpty() ||
	    TemplateProgram.Bindings.IsEmpty() || TemplateProgram.Bindings != Surface.Template ||
	    !Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive) || Slot.Version != SurfaceIR::Version ||
	    !Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty())
	{
		Error = TEXT("Missing authenticated surface template or incompatible material bindings.");
		return false;
	}
	// A QualitySwitch makes UE request a distinct map for each pin
	// that differs from Default. Keep the universal map for the other
	// levels. The code is shared, while each map owns its uniform data.
	static_assert(EMaterialQualityLevel::Num == 4);
	constexpr int32 Universal = EMaterialQualityLevel::Num;
	const auto& Source = TemplateProgram.Stream;
	const FSurfaceLayout* Maps[Universal + 1]{};
	if (TemplateProgram.NameEnd < 4 || TemplateProgram.NameEnd > Source.Num() - 4)
	{
		Error = TEXT("Invalid surface material name table.");
		return false;
	}
	int32 PreviousEnd = TemplateProgram.NameEnd;
	for (const FVariant& Variant : TemplateProgram.Variants)
	{
		const FSurfaceLayout& Layout = Variant.Surface;
		if (Layout.Start < PreviousEnd || Layout.Length <= 0 || Layout.Length > Source.Num() - 4 - Layout.Start ||
		    Layout.QualityOffset < Layout.Start || Layout.IdentityOffset <= Layout.QualityOffset ||
		    Layout.Identity == FSHAHash() || Layout.Feature >= ERHIFeatureLevel::Num || Layout.Quality > Universal ||
		    Maps[Layout.Quality] || !Layout.Matches(Source) ||
		    Layout.ImageOffset + Layout.ImageSize > Layout.Start + Layout.Length ||
		    Source[Layout.QualityOffset] != uint8(Layout.Quality))
		{
			Error = TEXT("The cooked material lacks isolated color and roughness defaults for this shader map.");
			return false;
		}
		FString NativeFeature;
		GetFeatureLevelName(Layout.Feature, NativeFeature);
		if (!FeatureLevel.Equals(NativeFeature))
		{
			Error = TEXT("The surface shader feature level is unavailable.");
			return false;
		}
		Maps[Layout.Quality] = &Layout;
		PreviousEnd = Layout.Start + Layout.Length;
	}
	if (QualityLevel < 0 || QualityLevel >= Universal || (!Maps[QualityLevel] && !Maps[Universal]))
	{
		Error = TEXT("No surface shader is available for the active material quality.");
		return false;
	}
	for (const SurfaceIR::FNode& Node : Surface.Nodes)
	{
		if (Node.Op == SurfaceIR::EOperation::Quality)
		{
			for (int32 Level = 0; Level < Universal; ++Level)
			{
				const int32 Branch = Node.Inputs[Level + 1];
				if (!Maps[Level] && Branch != INDEX_NONE && Branch != Node.Inputs[0])
				{
					Maps[Level] = Maps[Universal];
				}
			}
		}
	}
	TArray<FMaterialResourceLocOnDisk> Locations;
	int32 BodySize = 0;
	for (int32 Level = 0; Level <= Universal; ++Level)
	{
		if (const FSurfaceLayout* Layout = Maps[Level])
		{
			if (Layout->Length > MaxSectionSize - BodySize)
			{
				Error = TEXT("Surface permutations exceed the material stream budget.");
				return false;
			}
			Locations.Add(FMaterialResourceLocOnDisk{uint32(BodySize), uint8(Layout->Feature), uint8(Level)});
			BodySize += Layout->Length;
		}
	}
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, true);
	int32 Count = Locations.Num();
	Writer << Count;
	Writer.Serialize(const_cast<uint8*>(Source.GetData()) + 4, TemplateProgram.NameEnd - 4);
	Writer << Locations << BodySize;
	if (Writer.IsError() || Writer.Tell() > MaxSectionSize - BodySize - 4)
	{
		Error = TEXT("Surface resource table exceeds the native package budget.");
		return false;
	}
	for (const FMaterialResourceLocOnDisk& Location : Locations)
	{
		const int32 Quality = Location.QualityLevel;
		const FSurfaceLayout& Layout = *Maps[Quality];
		SurfaceIR::FValues Values;
		if (!SurfaceIR::Evaluate(Surface, FeatureLevel, Quality, Values, Error))
		{
			return false;
		}
		if (!FiniteComponents(Values.Color) || !FMath::IsFinite(Values.Roughness))
		{
			Error = TEXT("The surface shader produced a non-finite default value.");
			return false;
		}
		const FSHAHash Id = SurfaceIdentity(Layout, Slot, Quality, Values);
		if (Id == FSHAHash() || Id == Layout.Identity)
		{
			Error = TEXT("The specialized material map has no distinct cooked identity.");
			return false;
		}
		const int32 At = int32(Writer.Tell());
		Writer.Serialize(const_cast<uint8*>(Source.GetData()) + Layout.Start, Layout.Length);
		if (Writer.IsError() || Bytes.Num() != At + Layout.Length)
		{
			Error = TEXT("Unable to copy the native material resource.");
			return false;
		}
		uint8* Stream = Bytes.GetData() + At;
		uint8* Image = Stream + (Layout.ImageOffset - Layout.Start);
		FMemory::Memcpy(Image + Layout.ColorOffset, &Values.Color, ColorBytes);
		FMemory::Memcpy(Image + Layout.RoughnessOffset, &Values.Roughness, ScalarBytes);
		Stream[Layout.QualityOffset - Layout.Start] = uint8(Quality);
		FMemory::Memcpy(Stream + (Layout.IdentityOffset - Layout.Start), Id.Hash, IdentityBytes);
	}
	// Preserve the target cook's final Nanite usage flag.
	Writer.Serialize(const_cast<uint8*>(Source.GetData()) + Source.Num() - 4, 4);
	if (Writer.IsError())
	{
		Error = TEXT("Unable to finalize the native surface flags.");
		return false;
	}
	Out = MoveTemp(Bytes);
	return true;
}
} // namespace ModContent::MaterialMaps
