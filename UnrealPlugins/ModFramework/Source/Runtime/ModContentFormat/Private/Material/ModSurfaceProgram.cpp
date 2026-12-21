// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceProgram.cpp
 * @brief Checks and evaluates portable uniform surface expressions.
 */
#include "Material/ModSurfaceProgram.h"
#include "Material/ModTextureSurfaces.h"
#include "Texture/ModVirtualBlockLayout.h"
#include "Containers/Set.h"

#include "Containers/StringConv.h"
#include "Misc/PackageName.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#include <cfloat>

namespace ModContent::SurfaceIR
{
namespace
{
constexpr int32 MaxTemplateBytes = 1024;
constexpr int32 MaxPathBytes = 4 * NAME_SIZE;
constexpr int32 MaxSurfaceBytes = 1024 * 1024;

bool HasInputs(const FProgram& Program)
{
	return !Program.NumericInputs.IsEmpty();
}

bool NeedsRenderer(const FProgram& Program)
{
	return Program.HasTextureSwitch() ||
	       Program.Nodes.ContainsByPredicate(
	           [](const FNode& Node)
	           { return Node.Op == EOperation::ShadingPath || Node.Op == EOperation::VirtualTexture; });
}

// Parameter names are assertions about the source material. The
// matching tagged fields are checked before creating any native names.
bool ValidParameter(const FString& Name)
{
	if (Name.IsEmpty())
	{
		return true;
	}
	if (Name.Len() >= NAME_SIZE || Name.Equals(TEXT("None"), ESearchCase::IgnoreCase) ||
	    Name.Equals(TEXT("SelectionColor"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	for (TCHAR C : Name)
	{
		if (C < 32 || (C >= 127 && C < 160))
		{
			return false;
		}
	}
	// UE would shorten a bare numbered token such as "_7" to None.
	// A nonempty prefix is required for a numbered parameter.
	if (Name[0] == '_' && Name.Len() > 1 && Name.Len() <= 11 && (Name.Len() == 2 || Name[1] != '0'))
	{
		int64 Number = 0;
		for (int32 I = 1; I < Name.Len(); ++I)
		{
			if (Name[I] < '0' || Name[I] > '9')
			{
				return true;
			}
			Number = Number * 10 + Name[I] - '0';
		}
		return Number >= MAX_int32;
	}
	return true;
}

bool ValidNumericInputs(const FProgram& Program)
{
	if (Program.NumericInputs.Num() > MaxNumericInputs || !Program.ColorParameter.IsEmpty() ||
	    !Program.RoughnessParameter.IsEmpty())
	{
		return false;
	}
	const bool bAdditive = Program.Kind == EKind::AdditiveTexture;
	if (bAdditive)
	{
		// The installed color input remains a vector even when the
		// texture is renamed. Its name is valid for a numeric override.
		if (Program.Opacity == INDEX_NONE || !ValidParameter(Program.TextureParameter) ||
		    Program.TextureParameter.Equals(TEXT("Color"), ESearchCase::IgnoreCase))
		{
			return false;
		}
	}
	else if ((Program.Kind != EKind::Lit && Program.Kind != EKind::UnlitColor && Program.Kind != EKind::SolidColor) ||
	         !Program.TexturePath.IsEmpty() || !Program.TextureParameter.IsEmpty())
	{
		return false;
	}
	const TCHAR* Sample = Program.TextureParameter.IsEmpty() ? TEXT("LinearColor") : *Program.TextureParameter;
	int32 Previous = INDEX_NONE;
	for (const FNumericInput& Input : Program.NumericInputs)
	{
		if (Input.Node <= Previous || !Program.Nodes.IsValidIndex(Input.Node) || Input.Name.IsEmpty() ||
		    !ValidParameter(Input.Name) ||
		    (Program.HasAtlas() && Input.Name.Equals(AtlasCoordinates, ESearchCase::IgnoreCase)) ||
		    (bAdditive && Input.Name.Equals(Sample, ESearchCase::IgnoreCase)))
		{
			return false;
		}
		// Generated coordinate parameters never alias an instance override.
		for (const TCHAR* Name : TransformParameters)
		{
			if (UsesTint(Program.Kind) && Input.Name.Equals(Name, ESearchCase::IgnoreCase))
			{
				return false;
			}
		}
		// Match UE parameter identity without interning untrusted text.
		for (const FNumericInput& Other : Program.NumericInputs)
		{
			if (Other.Node >= Input.Node)
			{
				break;
			}
			if (Input.Name.Equals(Other.Name, ESearchCase::IgnoreCase))
			{
				return false;
			}
		}
		Previous = Input.Node;
		const FNode& Node = Program.Nodes[Input.Node];
		if (Node.Op != EOperation::Scalar && (Node.Op != EOperation::RGBA || !FMath::IsFinite(Node.Literal.A)))
		{
			return false;
		}
	}
	return true;
}

bool ValidBindings(const FProgram& Program)
{
	if ((Program.Opacity != INDEX_NONE && !UsesTint(Program.Kind)) ||
	    (Program.Kind == EKind::SolidColor && Program.Opacity == INDEX_NONE))
	{
		return false;
	}
	if (Program.Opacity != INDEX_NONE || HasInputs(Program))
	{
		return ValidNumericInputs(Program);
	}
	if (!ValidParameter(Program.ColorParameter) || !ValidParameter(Program.RoughnessParameter) ||
	    !ValidParameter(Program.TextureParameter))
	{
		return false;
	}
	if (Program.Kind == EKind::AdditiveTexture)
	{
		// Literal bindings retain the installed shader's parameter names.
		const FStringView Color = Program.ColorParameter.IsEmpty() ? TEXT("Color") : *Program.ColorParameter;
		const FStringView Texture =
		    Program.TextureParameter.IsEmpty() ? TEXT("LinearColor") : *Program.TextureParameter;
		return !HasInputs(Program) && Program.RoughnessParameter.IsEmpty() &&
		       !Color.Equals(Texture, ESearchCase::IgnoreCase);
	}
	if (Program.Kind == EKind::UnlitTexture)
	{
		return !HasInputs(Program) && Program.ColorParameter.IsEmpty() && Program.RoughnessParameter.IsEmpty();
	}
	if (!Program.TextureParameter.IsEmpty())
	{
		return false;
	}
	const int32 Vector = Program.Color;
	const int32 Scalar = Program.Roughness;
	if (!Program.ColorParameter.IsEmpty() &&
	    (!Program.Nodes.IsValidIndex(Vector) || Program.Nodes[Vector].Op != EOperation::RGBA ||
	     !FMath::IsFinite(Program.Nodes[Vector].Literal.A)))
	{
		return false;
	}
	return Program.RoughnessParameter.IsEmpty() ||
	       (Program.Kind == EKind::Lit && Program.Nodes.IsValidIndex(Scalar) &&
	        Program.Nodes[Scalar].Op == EOperation::Scalar &&
	        !Program.RoughnessParameter.Equals(Program.ColorParameter, ESearchCase::IgnoreCase));
}

bool ValidTexturePath(const FString& Path)
{
	FString Package, Asset;
	if (Path.IsEmpty() || Path.Len() >= NAME_SIZE || FCString::Strlen(*Path) != Path.Len() ||
	    !Path.Equals(Path.ToLower(), ESearchCase::CaseSensitive) || !Path.Split(TEXT("."), &Package, &Asset) ||
	    !FPackageName::IsValidTextForLongPackageName(Package) || !Package.Mid(1).Contains(TEXT("/")) ||
	    !IsSafePath(Package.Mid(1)) || Package.StartsWith(TEXT("/script/")) || Package.StartsWith(TEXT("/temp/")) ||
	    Package.StartsWith(TEXT("/memory/")) || Asset.IsEmpty() || Asset == TEXT("None"))
	{
		return false;
	}
	for (TCHAR Character : Asset)
	{
		if (Character < 32 || Character == 127 || Character == '\\' ||
		    FCString::Strchr(INVALID_OBJECTNAME_CHARACTERS, Character))
		{
			return false;
		}
	}
	return true;
}

// Strings are length-prefixed UTF-8. Only optional parameter names
// may be empty. Texture paths must always identify an asset.
bool ReadSymbol(FMemoryReader& Reader, FString& Out, bool bTexturePath = false)
{
	int32 Length = 0;
	Reader << Length;
	if (Reader.IsError() || Length < 0 || Length > MaxPathBytes || Length > Reader.TotalSize() - Reader.Tell())
	{
		return false;
	}
	if (!Length)
	{
		Out.Reset();
		return !bTexturePath;
	}
	TArray<ANSICHAR> Bytes;
	Bytes.SetNumUninitialized(Length);
	Reader.Serialize(Bytes.GetData(), Length);
	if (Reader.IsError())
	{
		return false;
	}
	const FUTF8ToTCHAR Input(Bytes.GetData(), Length);
	Out = FString(Input.Length(), Input.Get());
	if (bTexturePath ? !ValidTexturePath(Out) : !ValidParameter(Out))
	{
		return false;
	}
	const FTCHARToUTF8 Encoded(*Out);
	return Encoded.Length() == Length && FMemory::Memcmp(Bytes.GetData(), Encoded.Get(), Length) == 0;
}

bool WriteSymbol(FMemoryWriter& Writer, const FString& Value)
{
	const FTCHARToUTF8 Encoded(*Value, Value.Len());
	int32 Length = Encoded.Length();
	if (Length > MaxPathBytes)
	{
		return false;
	}
	Writer << Length;
	if (Length)
	{
		const FUTF8ToTCHAR RoundTrip(Encoded.Get(), Length);
		if (RoundTrip.Length() != Value.Len() || FMemory::Memcmp(RoundTrip.Get(), *Value, Value.Len() * sizeof(TCHAR)))
		{
			return false;
		}
		Writer.Serialize(const_cast<void*>(static_cast<const void*>(Encoded.Get())), Length);
	}
	return !Writer.IsError();
}

// Indices belong to the source material. A host cook can enumerate
// textures in a different order, even for the same three sample roles.
const FTextureSurface* LibrarySurface(const FProgram& Program)
{
	const auto* Recipe = Program.Template.Num() == SurfaceSelectorSize ? TextureSurface(Program.Template[0]) : nullptr;
	if (!Program.HasInactiveMask())
	{
		return Recipe;
	}
	// Validate all stored mask controls using the corresponding masked
	// recipe, even when the active shader reads the separate opacity pin.
	if (!Recipe || Recipe->Blend == ESurfaceBlend::Masked)
	{
		return nullptr;
	}
	FTextureSurface Mask = *Recipe;
	// The solid lit shader uses its fourth lane for roughness. Only
	// an unlit descendant can consume the stored solid mask.
	if (Program.HasLightingInputs() && !Mask.bHasTexture)
	{
		Mask.bLit = false;
	}
	return TextureSurface(SurfacePermutation(Mask, ESurfaceBlend::Masked, Mask.bTwoSided, Program.DeclaredFlags()));
}

// All alternatives live in a single UE cache. Two parameters may use
// the same default texture, but a name must identify one global binding
// and a physical texture cannot change sampler role.
bool ValidTextureSwitches(const FProgram& Program, const FTextureSurface& Recipe)
{
	if (Program.Kind != EKind::AdditiveTexture || !Recipe.bHasTexture || Program.NumericInputs.Num() > MaxNumericInputs)
	{
		return false;
	}
	const bool Enabled[] = {true, Recipe.bNormal, Recipe.bORM, Program.HasCoverageTexture()};
	const TCHAR* Fallback[] = {TEXT("LinearColor"), TEXT("UMF_Normal"), TEXT("UMF_Masks"), TEXT("UMF_Coverage")};
	static_assert(UE_ARRAY_COUNT(Enabled) == TextureRoleCount && UE_ARRAY_COUNT(Fallback) == TextureRoleCount);
	struct FIdentity
	{
		int32 Role;
		int32 Index;
		int32 Height;
		bool bVirtual;
		bool operator==(const FIdentity& Other) const = default;
	};
	TMap<FString, FIdentity> Textures;
	TSet<int32> Ordinals;
	TSet<FString> Names;
	Names.Add(TEXT("Color"));
	for (const auto& Input : Program.NumericInputs)
	{
		Names.Add(Input.Name);
	}
	for (int32 Role = 0; Role < TextureRoleCount; ++Role)
	{
		const FTextureRoute& Route = Program.Routes[Role];
		if (!Enabled[Role])
		{
			const auto Base = Program.Texture(Role, 0);
			if (!Route.Extras.IsEmpty() || Base.Index != INDEX_NONE || !Base.Path.IsEmpty() ||
			    !Base.Parameter.IsEmpty())
			{
				return false;
			}
			continue;
		}

		bool bLiteral = false;
		TSet<FString> Literals;
		for (int32 I = 0; I <= Route.Extras.Num(); ++I)
		{
			const auto Binding = Program.Texture(Role, I);
			if (Binding.Index < 0 || Binding.Index >= MaxTextureBindings || !ValidTexturePath(Binding.Path) ||
			    !ValidParameter(Binding.Parameter))
			{
				return false;
			}
			const FIdentity Key{Role, Binding.Index, Binding.Atlas.Height, Binding.bVirtual};
			if (const auto* Existing = Textures.Find(Binding.Path))
			{
				if (*Existing != Key)
				{
					return false;
				}
			}
			else
			{
				if (Ordinals.Contains(Binding.Index))
				{
					return false;
				}
				Textures.Add(Binding.Path, Key);
				Ordinals.Add(Binding.Index);
			}
			if (Binding.Parameter.IsEmpty())
			{
				if (Binding.Atlas.IsSet())
				{
					// Different rows or time inputs can share one texture cache entry.
					for (int32 J = 0; J < I; ++J)
					{
						const auto Previous = Program.Texture(Role, J);
						if (Previous.Index == Binding.Index && Previous.Atlas == Binding.Atlas)
						{
							return false;
						}
					}
				}
				else
				{
					if (Literals.Contains(Binding.Path))
					{
						return false;
					}
					Literals.Add(Binding.Path);
				}
				bLiteral = true;
			}
			else
			{
				if (Names.Contains(Binding.Parameter))
				{
					return false;
				}
				Names.Add(Binding.Parameter);
			}
		}
		if (bLiteral)
		{
			if (Names.Contains(Fallback[Role]))
			{
				return false;
			}
			Names.Add(Fallback[Role]);
		}
	}
	for (int32 I = 0; I < Ordinals.Num(); ++I)
	{
		if (!Ordinals.Contains(I))
		{
			return false;
		}
	}
	return true;
}

bool FullCoverage(const FProgram& Program, int32 Alpha)
{
	return Program.Nodes.IsValidIndex(Alpha) && Program.Nodes[Alpha].Op == EOperation::Scalar &&
	       Program.Nodes[Alpha].Literal.R == 1.f &&
	       !Program.NumericInputs.ContainsByPredicate([Alpha](const FNumericInput& Input)
	                                                  { return Input.Node == Alpha; });
}

bool ValidSurfaceInputs(const FProgram& Program)
{
	const uint16 Flags = Program.DeclaredFlags();
	const uint16 Samples = Flags & (BaseColorSample | EmissiveSample);
	const bool bLighting = Program.HasLightingInputs();
	const bool bBlend = Program.HasBlendInputs();
	if ((!bLighting &&
	     (Samples || Program.AlternateColor != INDEX_NONE || Program.AlternateLightingAlpha != INDEX_NONE)) ||
	    (!bBlend && (Program.AlternateAlpha != INDEX_NONE || (Flags & (OpacitySample | OpacityBeforeDOF)))))
	{
		return false;
	}
	if (!bLighting && !bBlend)
	{
		return true;
	}
	const auto* Active = TextureSurface(Program.Template[0]);
	if (!Active || !UsesTint(Program.Kind) || !Program.Nodes.IsValidIndex(Program.Opacity) || Active->bParticle ||
	    Active->bParticleOpacity)
	{
		return false;
	}
	if (bLighting &&
	    (Active->bUI || Active->bHasTexture != bool(Samples) || !Program.Nodes.IsValidIndex(Program.AlternateColor) ||
	     !Program.Nodes.IsValidIndex(Program.AlternateLightingAlpha) || (UsesOpacity(Active->Blend) && !bBlend)))
	{
		return false;
	}
	if (bBlend)
	{
		// Both unlit layouts must exist. In particular a textured UI
		// material needs a color alpha sample and has no opaque shader.
		FTextureSurface Unlit = *Active;
		Unlit.bLit = false;
		if (!Program.Nodes.IsValidIndex(Program.AlternateAlpha) || Program.Transforms[TreeControl] != INDEX_NONE ||
		    !SurfacePermutation(Unlit, ESurfaceBlend::Translucent, Active->bTwoSided, Flags) ||
		    !SurfacePermutation(Unlit, ESurfaceBlend::Masked, Active->bTwoSided, Flags) ||
		    SurfacePermutation(*Active, Active->Blend, Active->bTwoSided, Flags) != Program.Template[0])
		{
			return false;
		}
	}
	// Only solid masks read tint A for coverage. Other nontransparent
	// unlit shaders require one, independently of fade or roughness.
	const bool bSolidMask =
	    !Active->bHasTexture && (Active->Blend == ESurfaceBlend::Masked || Program.HasInactiveMask());
	const int32 Coverage = Active->bLit                 ? Program.AlternateLightingAlpha
	                       : UsesOpacity(Active->Blend) ? Program.AlternateAlpha
	                                                    : Program.Opacity;
	return bSolidMask || FullCoverage(Program, Coverage);
}

bool ValidMaps(const FProgram& Program, const FTextureSurface* Recipe)
{
	if (!ValidSurfaceInputs(Program) || !ValidMaskClip(Program.ClipValue) ||
	    (Program.ClipValue != DefaultMaskClip && (!Recipe || Recipe->Blend != ESurfaceBlend::Masked)) ||
	    (Program.bStaticInstance &&
	     (!Recipe || (Recipe->bUI && UsesOpacity(Recipe->Blend) && !Program.HasBlendInputs()))))
	{
		return false;
	}
	const int32 Packed = Program.Transforms[PackedMask];
	if (Packed != INDEX_NONE)
	{
		// The sampler source is fixed at authoring time. It must not
		// become an instance parameter or select a missing texture.
		if (!Recipe || Recipe->Blend != ESurfaceBlend::Masked || !Recipe->bORM || !Recipe->bSampleAlpha ||
		    Program.HasCoverageTexture() || !Program.Nodes.IsValidIndex(Packed) ||
		    Program.Nodes[Packed].Op != EOperation::RGBA ||
		    Program.Nodes[Packed].Literal != FLinearColor(1.f, 0.f, 0.f, 0.f) ||
		    Program.NumericInputs.ContainsByPredicate([Packed](const FNumericInput& Input)
		                                              { return Input.Node == Packed; }))
		{
			return false;
		}
	}
	// Without interpolation settings the host always uses the first input.
	if (Program.Transforms[MaskTarget] != INDEX_NONE && Program.Transforms[MaskSettings] == INDEX_NONE)
	{
		return false;
	}
	for (int32 Index : {MaskWeights, MaskTarget, MaskSettings})
	{
		const int32 Root = Program.Transforms[Index];
		if (Root != INDEX_NONE && (!Recipe || Recipe->Blend != ESurfaceBlend::Masked || !Recipe->bHasTexture ||
		                           !Recipe->bSampleAlpha || !Program.Nodes.IsValidIndex(Root)))
		{
			return false;
		}
	}
	const int32 Tree = Program.Transforms[TreeControl];
	for (int32 Index : {TreeBend, TreeFacing})
	{
		const int32 Root = Program.Transforms[Index];
		if (Root != INDEX_NONE && (Tree == INDEX_NONE || !Program.Nodes.IsValidIndex(Root)))
		{
			return false;
		}
	}
	if (Tree != INDEX_NONE && (!Recipe || !Recipe->SupportsSpeedTree() || !Program.Nodes.IsValidIndex(Tree)))
	{
		return false;
	}
	for (const auto& Route : Program.Routes)
	{
		if (!Route.Choice.Canonical(Route.Extras.Num()))
		{
			return false;
		}
	}
	for (int32 Role = 0; Role < TextureRoleCount; ++Role)
	{
		for (int32 Channel = 0; Channel < MaxUVChannels; ++Channel)
		{
			const int32 Weight = Program.Transforms[UVWeightIndex(Channel, Role)];
			if (Weight != INDEX_NONE && (!Recipe || Channel >= Recipe->UVChannelCount() ||
			                             Program.Transforms[Role] == INDEX_NONE || !Program.Nodes.IsValidIndex(Weight)))
			{
				return false;
			}
		}
		// Pans must form a dense prefix rooted at a valid transform.
		bool bPrevious = Program.Transforms[Role] != INDEX_NONE;
		for (int32 Pan = 0; Pan < MaxUVPans; ++Pan)
		{
			const int32 Motion = Program.Transforms[PanMotionIndex(Pan, Role)];
			const int32 Settings = Program.Transforms[PanSettingsIndex(Pan, Role)];
			if ((Motion != INDEX_NONE && (!bPrevious || !Program.Nodes.IsValidIndex(Motion))) ||
			    (Settings != INDEX_NONE && (Motion == INDEX_NONE || !Program.Nodes.IsValidIndex(Settings))))
			{
				return false;
			}
			bPrevious = Motion != INDEX_NONE;
		}
		if (Program.Transforms[Role] != INDEX_NONE &&
		    (!Recipe || !(Recipe->ActiveRoles(Program.DeclaredFlags()) & (1u << Role)) ||
		     !Program.Nodes.IsValidIndex(Program.Transforms[Role]) ||
		     (!Role && Program.BaseUsesAtlas() &&
		      !Program.Routes[0].Extras.ContainsByPredicate([](const FTextureAlternative& Input)
		                                                    { return !Input.Atlas.IsSet(); }))))
		{
			return false;
		}
	}
	if (Program.HasTextureSwitch())
	{
		return Recipe && ValidTextureSwitches(Program, *Recipe);
	}
	const bool bNormal = Recipe && Recipe->bNormal;
	const bool bORM = Recipe && Recipe->bORM;
	const int32 Count = 1 + int32(bNormal) + int32(bORM) + int32(Program.HasCoverageTexture());
	if (Program.TextureIndex < 0 || Program.TextureIndex >= Count)
	{
		return false;
	}
	TSet<FString> Paths;
	TSet<FString> Names;
	Paths.Add(Program.TexturePath);
	Names.Add(Program.TextureParameter.IsEmpty() ? FString(TEXT("LinearColor")) : Program.TextureParameter);
	uint32 Used = 1u << Program.TextureIndex;
	const auto Check = [&](const FTextureInput& Map, bool bExpected, const TCHAR* Original)
	{
		if (!bExpected)
		{
			return Map.Index == INDEX_NONE && Map.Path.IsEmpty() && Map.Parameter.IsEmpty();
		}
		const FString Name = Map.Parameter.IsEmpty() ? FString(Original) : Map.Parameter;
		if (Map.Index < 0 || Map.Index >= Count || (Used & (1u << Map.Index)) || !ValidTexturePath(Map.Path) ||
		    !ValidParameter(Name) || Paths.Contains(Map.Path) || Names.Contains(Name) || Name == TEXT("Color"))
		{
			return false;
		}
		Paths.Add(Map.Path);
		Names.Add(Name);
		Used |= 1u << Map.Index;
		return true;
	};
	if (!Check(Program.Normal, bNormal, TEXT("UMF_Normal")) || !Check(Program.ORM, bORM, TEXT("UMF_Masks")) ||
	    !Check(Program.Coverage, Program.HasCoverageTexture(), TEXT("UMF_Coverage")))
	{
		return false;
	}
	return Count == 1 || !Program.NumericInputs.ContainsByPredicate([&](const FNumericInput& Input)
	                                                                { return Names.Contains(Input.Name); });
}

bool WriteMaps(FMemoryWriter& Writer, const FProgram& Program)
{
	const FTextureSurface* Recipe = LibrarySurface(Program);
	if (!Recipe)
	{
		return false;
	}
	int32 Color = Program.TextureIndex;
	Writer << Color;
	const auto Write = [&](const FTextureInput& Map)
	{
		int32 Index = Map.Index;
		Writer << Index;
		return WriteSymbol(Writer, Map.Path) && WriteSymbol(Writer, Map.Parameter);
	};
	return (!Recipe->bNormal || Write(Program.Normal)) && (!Recipe->bORM || Write(Program.ORM)) &&
	       (!Program.HasCoverageTexture() || Write(Program.Coverage));
}

bool ReadMaps(FMemoryReader& Reader, FProgram& Program)
{
	const FTextureSurface* Recipe = LibrarySurface(Program);
	if (!Recipe)
	{
		return false;
	}
	Reader << Program.TextureIndex;
	const auto Read = [&](FTextureInput& Map)
	{
		Reader << Map.Index;
		return ReadSymbol(Reader, Map.Path, true) && ReadSymbol(Reader, Map.Parameter);
	};
	return (!Recipe->bNormal || Read(Program.Normal)) && (!Recipe->bORM || Read(Program.ORM)) &&
	       (!Program.HasCoverageTexture() || Read(Program.Coverage)) && !Reader.IsError();
}

enum class ESampleMode : uint8
{
	Standard,
	Virtual,
	Atlas
};

void TransferAtlas(FArchive& Ar, FAtlasInput& Input)
{
	Ar << Input.Time << Input.Row << Input.Height;
}

// The base binding remains in its original position. A constant role
// needs only a zero count, even if the other two roles switch textures.
bool WriteTextureRoutes(FMemoryWriter& Writer, const FProgram& Program)
{
	for (const auto& Route : Program.Routes)
	{
		uint8 Count = uint8(Route.Extras.Num());
		Writer << Count;
		if (!Count)
		{
			continue;
		}
		static_assert(FTextureChoice::Count <= 256);
		for (const auto Slot : Route.Choice.Slots)
		{
			uint8 Option = uint8(Slot);
			Writer << Option;
		}
		for (const auto& Binding : Route.Extras)
		{
			int32 Index = Binding.Index;
			ESampleMode Mode = Binding.Atlas.IsSet() ? ESampleMode::Atlas
			                   : Binding.bVirtual    ? ESampleMode::Virtual
			                                         : ESampleMode::Standard;
			Writer << Index << Mode;
			if (Mode == ESampleMode::Atlas)
			{
				auto Atlas = Binding.Atlas;
				TransferAtlas(Writer, Atlas);
			}
			if (!WriteSymbol(Writer, Binding.Path) || !WriteSymbol(Writer, Binding.Parameter) ||
			    Writer.Tell() > MaxSurfaceBytes)
			{
				return false;
			}
		}
	}
	return !Writer.IsError();
}

bool ReadTextureRoutes(FMemoryReader& Reader, FProgram& Program)
{
	for (auto& Route : Program.Routes)
	{
		uint8 Count = 0;
		Reader << Count;
		if (Reader.IsError() || Count >= FTextureChoice::Count)
		{
			return false;
		}
		if (!Count)
		{
			continue;
		}
		for (auto& Slot : Route.Choice.Slots)
		{
			uint8 Option = 0;
			Reader << Option;
			Slot = Option;
		}
		if (Reader.IsError() || !Route.Choice.Canonical(Count) || Count * 13 > Reader.TotalSize() - Reader.Tell())
		{
			return false;
		}
		Route.Extras.Reserve(Count);
		for (int32 I = 0; I < Count; ++I)
		{
			auto& Binding = Route.Extras.AddDefaulted_GetRef();
			ESampleMode Mode = ESampleMode::Standard;
			Reader << Binding.Index << Mode;
			Binding.bVirtual = Mode == ESampleMode::Virtual;
			if (Mode == ESampleMode::Atlas)
			{
				TransferAtlas(Reader, Binding.Atlas);
				if (!Binding.Atlas.IsSet())
				{
					return false;
				}
			}
			if (Mode > ESampleMode::Atlas || !ReadSymbol(Reader, Binding.Path, true) ||
			    !ReadSymbol(Reader, Binding.Parameter))
			{
				return false;
			}
		}
	}
	return !Reader.IsError();
}

// The only variable part of this UE 5.6 selector is the host revision.
// The renderer later authenticates that revision against its own asset.
// Constructing the fixed fields avoids reading untrusted string lengths
// and keeps Engine dependencies out of the portable format module.
bool ValidTemplate(const TArray<uint8>& Bytes, EKind Model)
{
	const bool bLit = Model == EKind::Lit;
	const bool bAdditive = Model == EKind::AdditiveTexture;
	const bool bTexture = Model == EKind::UnlitTexture || bAdditive;
	if (!bLit && !bTexture && Model != EKind::UnlitColor)
	{
		return false;
	}
	TArray<uint8> Expected;
	FMemoryWriter Writer(Expected, true);
	const TCHAR* Asset = bLit        ? TemplatePath
	                     : bAdditive ? AdditiveTemplatePath
	                     : bTexture  ? TextureTemplatePath
	                                 : ColorTemplatePath;
	FString Path = FString(Asset).ToLower();
	uint8 Instance = 0;
	Writer << Instance << Path << Path;
	if (Bytes.Num() < Writer.Tell() + int64(sizeof(FGuid)))
	{
		return false;
	}
	FGuid Revision;
	FMemory::Memcpy(&Revision, Bytes.GetData() + Writer.Tell(), sizeof(Revision));
	if (!Revision.IsValid())
	{
		return false;
	}

	// UE 5.6 host bindings use the surface domain. Only the additive
	// template selects BLEND_Additive and renders both sides.
	uint8 Domain = 0, Blend = bAdditive ? 3 : 0, TwoSided = bAdditive ? 1 : 0;
	uint16 Shading = bLit ? 2 : 1;
	Writer << Revision << Domain << Blend << Shading << TwoSided;
	for (uint8 Kind = 0; Kind < 9; ++Kind)
	{
		int32 Count = (Kind == 0 && bLit) || (Kind == 1 && Model != EKind::UnlitTexture) || (Kind == 3 && bTexture);
		Writer << Kind << Count;
		if (Count)
		{
			FString Name = Kind == 0   ? TEXT("roughness")
			               : Kind == 1 ? TEXT("color")
			               : bAdditive ? TEXT("linearcolor")
			                           : TEXT("texture");
			uint8 Global = 2;
			int32 Index = INDEX_NONE;
			Writer << Name << Global << Index;
		}
	}
	int32 Textures = bTexture ? 1 : 0, Collections = 0;
	Writer << Textures;
	if (bTexture)
	{
		FString DefaultTexture = bAdditive ? TEXT("/engine/enginematerials/defaultwhitegrid_low.defaultwhitegrid_low")
		                                   : TEXT("/engine/enginematerials/defaultdiffuse.defaultdiffuse");
		Writer << DefaultTexture;
	}
	Writer << Collections;
	return !Writer.IsError() && Expected == Bytes;
}

int32 Arity(EOperation Op)
{
	switch (Op)
	{
	case EOperation::Scalar:
	case EOperation::RGB:
	case EOperation::RGBA:
		return 0;
	case EOperation::Channels:
	case EOperation::Abs:
	case EOperation::Saturate:
	case EOperation::Floor:
	case EOperation::Ceil:
	case EOperation::Frac:
	case EOperation::Periodic:
	case EOperation::Sign:
	case EOperation::Trunc:
	case EOperation::Length:
	case EOperation::Normalize:
	case EOperation::Round:
	case EOperation::Sin:
	case EOperation::Cos:
	case EOperation::Atan:
	case EOperation::Sqrt:
		return 1;
	case EOperation::Append:
	case EOperation::Min:
	case EOperation::Max:
	case EOperation::Dot:
	case EOperation::Add:
	case EOperation::Subtract:
	case EOperation::Multiply:
	case EOperation::Divide:
	case EOperation::Cross:
	case EOperation::Fmod:
	case EOperation::VirtualTexture:
		return 2;
	case EOperation::Lerp:
		return 3;
	case EOperation::Feature:
	case EOperation::ShadingPath:
		return 4;
	case EOperation::Quality:
		return 5;
	default:
		return INDEX_NONE;
	}
}

bool TransferNode(FArchive& Ar, FNode& Node)
{
	uint8 Code = static_cast<uint8>(Node.Op);
	Ar << Code;
	Node.Op = static_cast<EOperation>(Code);
	const int32 Count = Arity(Node.Op);
	if (Count < 0)
	{
		return false;
	}
	if (!Count)
	{
		Ar << Node.Literal.R;
		if (Node.Op != EOperation::Scalar)
		{
			Ar << Node.Literal.G << Node.Literal.B;
		}
		if (Node.Op == EOperation::RGBA)
		{
			Ar << Node.Literal.A;
		}
	}
	for (int32 I = 0; I < Count; ++I)
	{
		Ar << Node.Inputs[I];
	}
	if (Node.Op == EOperation::Channels)
	{
		Ar << Node.Channels;
	}
	return !Ar.IsError();
}

bool ValidGraph(const FProgram& Program)
{
	const auto& Nodes = Program.Nodes;
	const bool bAdditive = UsesTint(Program.Kind);
	if (Program.Kind == EKind::AdditiveTexture && !ValidTexturePath(Program.TexturePath))
	{
		return false;
	}
	if (bAdditive && Program.Opacity == INDEX_NONE)
	{
		// A direct tint contains one literal and no graph edges.
		if (Program.Color != 0 || Program.Roughness != INDEX_NONE || Nodes.Num() != 1 ||
		    Nodes[0].Op != EOperation::RGBA || Nodes[0].Channels)
		{
			return false;
		}
		for (int32 Input : Nodes[0].Inputs)
		{
			if (Input != INDEX_NONE)
			{
				return false;
			}
		}
		return true;
	}
	const bool bLit = Program.Kind == EKind::Lit;
	if ((!bLit && !bAdditive && Program.Kind != EKind::UnlitColor) || (!bAdditive && !Program.TexturePath.IsEmpty()) ||
	    Nodes.Num() > MaxNodes || !Nodes.IsValidIndex(Program.Color) ||
	    (bLit ? !Nodes.IsValidIndex(Program.Roughness) : Program.Roughness != INDEX_NONE) ||
	    (bAdditive && !Nodes.IsValidIndex(Program.Opacity)))
	{
		return false;
	}
	TBitArray<> Used(false, Nodes.Num());
	Used[Program.Color] = true;
	if (Program.HasLightingInputs())
	{
		Used[Program.AlternateColor] = true;
		Used[Program.AlternateLightingAlpha] = true;
	}
	if (Program.HasBlendInputs())
	{
		Used[Program.AlternateAlpha] = true;
	}
	for (const int32 Root : Program.Transforms)
	{
		if (Root != INDEX_NONE)
		{
			Used[Root] = true;
		}
	}
	for (int32 I = 0; I <= Program.Routes[0].Extras.Num(); ++I)
	{
		const auto Atlas = Program.Texture(0, I).Atlas;
		if (Atlas.IsSet())
		{
			Used[Atlas.Time] = true;
			Used[Atlas.Row] = true;
		}
	}
	if (bLit || bAdditive)
	{
		Used[bLit ? Program.Roughness : Program.Opacity] = true;
	}
	for (int32 Index = Nodes.Num() - 1; Index >= 0; --Index)
	{
		const FNode& Node = Nodes[Index];
		// VirtualTexture requires both inputs, unlike switches with a default.
		const bool bOptionalPins =
		    Node.Op == EOperation::Feature || Node.Op == EOperation::Quality || Node.Op == EOperation::ShadingPath;
		const int32 Count = Arity(Node.Op);
		if (Count < 0 || !Used[Index] || (Node.Op == EOperation::Channels) != (Node.Channels != 0))
		{
			return false;
		}
		// Keep author-side validation lossless. An extra edge
		// beyond the opcode's arity would disappear during encoding.
		if (bAdditive)
		{
			for (int32 I = Count; I < int32(UE_ARRAY_COUNT(Node.Inputs)); ++I)
			{
				if (Node.Inputs[I] != INDEX_NONE)
				{
					return false;
				}
			}
		}
		for (int32 I = 0; I < Count; ++I)
		{
			const int32 Input = Node.Inputs[I];
			if (I && bOptionalPins && Input == INDEX_NONE)
			{
				continue;
			}
			if (Input < 0 || Input >= Index)
			{
				return false;
			}
			Used[Input] = true;
		}
	}
	if (HasInputs(Program))
	{
		// Each branch participates in this dependency check, including
		// overrides not selected on the current authoring machine.
		bool Dynamic[MaxNodes]{};
		for (const FNumericInput& Input : Program.NumericInputs)
		{
			Dynamic[Input.Node] = true;
		}
		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			const FNode& Node = Nodes[Index];
			for (int32 I = 0; I < Arity(Node.Op); ++I)
			{
				const int32 Input = Node.Inputs[I];
				if (Input != INDEX_NONE && Dynamic[Input])
				{
					// An instance may override the divisor with zero.
					if ((Node.Op == EOperation::Divide || Node.Op == EOperation::Fmod) && I == 1)
					{
						return false;
					}
					Dynamic[Index] = true;
				}
			}
		}
	}
	return true;
}

/// One typed default and its sign guarantee across instance overrides.
struct FSample
{
	FLinearColor Value = FLinearColor::Black;
	int32 Width = 1;
	int32 Steps = 1;
	bool bDynamic = false;
	bool bNonNegative = false;

	float Channel(int32 Index) const
	{
		return Value.Component(Width == 1 ? 0 : Index);
	}

	// Only constant expressions can use their current value as proof.
	bool IsNonNegative() const
	{
		if (bDynamic)
		{
			return bNonNegative;
		}
		for (int32 I = 0; I < Width; ++I)
		{
			if (Value.Component(I) < 0.f)
			{
				return false;
			}
		}
		return true;
	}

	bool Valid() const
	{
		for (int32 I = 0; I < Width; ++I)
		{
			if (!FMath::IsFinite(Value.Component(I)))
			{
				return false;
			}
		}
		return true;
	}
};

bool VectorMagnitude(const FSample& Input, bool bNormalize, FSample& Out)
{
	if (!bNormalize && Input.Width == 1)
	{
		// UE compiles scalar length as abs, avoiding overflow in x*x.
		Out.Value.R = FMath::Abs(Input.Value.R);
		return true;
	}
	float Squared = 0.f;
	for (int32 I = 0; I < Input.Width; ++I)
	{
		Squared += FMath::Square(Input.Channel(I));
	}
	if (!FMath::IsFinite(Squared))
	{
		return false;
	}
	if (!bNormalize)
	{
		Out.Value.R = FMath::Sqrt(Squared);
		return true;
	}
	// UE 5.6 preshaders bound the magnitude before taking its reciprocal.
	const float Inverse = FMath::InvSqrt(FMath::Max(Squared, UE_DELTA * UE_DELTA));
	Out.Width = Input.Width;
	for (int32 I = 0; I < Out.Width; ++I)
	{
		Out.Value.Component(I) = Input.Channel(I) * Inverse;
	}
	return true;
}

bool Unary(const FNode& Node, const FSample& Input, bool bVectorLeaf, FSample& Out)
{
	Out.Steps = FMath::Min(Input.Steps + 2, MaxExpressionSteps + 1);
	Out.bDynamic = Input.bDynamic;
	// Every unary operation here preserves a nonnegative input except
	// sine and cosine. A positive parameter default alone cannot prove
	// a square root is defined after an instance overrides that value.
	const bool bPeriodic = Node.Op == EOperation::Sin || Node.Op == EOperation::Cos;
	if ((bPeriodic || Node.Op == EOperation::Atan) && Input.Width != 1)
	{
		return false;
	}
	if (Node.Op == EOperation::Sqrt && !Input.IsNonNegative())
	{
		return false;
	}
	Out.bNonNegative = Node.Op == EOperation::Abs || Node.Op == EOperation::Saturate || Node.Op == EOperation::Frac ||
	                   Node.Op == EOperation::Length || (!bPeriodic && Input.bNonNegative);
	if (Node.Op == EOperation::Length || Node.Op == EOperation::Normalize)
	{
		return VectorMagnitude(Input, Node.Op == EOperation::Normalize, Out);
	}
	if (Node.Op == EOperation::Channels)
	{
		// Only a direct edge to an RGBA leaf can read the alpha of a
		// vector parameter. Switches preserve the normal RGB output.
		const int32 Width = bVectorLeaf ? 4 : Input.Width;
		if (!Node.Channels || Node.Channels >= (1 << Width))
		{
			return false;
		}
		Out.Width = 0;
		for (int32 I = 0; I < Width; ++I)
		{
			if (Node.Channels & (1 << I))
			{
				Out.Value.Component(Out.Width++) = Input.Value.Component(I);
			}
		}
		return true;
	}
	Out.Width = Input.Width;
	for (int32 I = 0; I < Out.Width; ++I)
	{
		const float X = Input.Channel(I);
		float& Result = Out.Value.Component(I);
		switch (Node.Op)
		{
		case EOperation::Abs:
			Result = FMath::Abs(X);
			break;
		case EOperation::Saturate:
			Result = FMath::Clamp(X, 0.f, 1.f);
			break;
		case EOperation::Floor:
			Result = FMath::FloorToFloat(X);
			break;
		case EOperation::Ceil:
			Result = FMath::CeilToFloat(X);
			break;
		case EOperation::Periodic:
			// UE inlines constants and applies PeriodicHint in a live preshader.
			Result = Input.bDynamic ? X - FMath::TruncToFloat(X) : X;
			break;
		case EOperation::Frac:
			Result = X - FMath::FloorToFloat(X);
			break;
		case EOperation::Sign:
			Result = FMath::Sign(X);
			break;
		case EOperation::Trunc:
			Result = FMath::TruncToFloat(X);
			break;
		case EOperation::Round:
			Result = FMath::RoundToFloat(X);
			break;
		case EOperation::Sin:
			Result = FMath::Sin(X);
			break;
		case EOperation::Cos:
			Result = FMath::Cos(X);
			break;
		case EOperation::Atan:
			Result = FMath::Atan(X);
			break;
		case EOperation::Sqrt:
			Result = FMath::Sqrt(X);
			break;
		default:
			return false;
		}
	}
	return true;
}

// References into the sample table compare equal only for the same node.
// Equal parameter defaults can change independently.
bool NonNegativeResult(EOperation Op, const FSample& A, const FSample& B)
{
	switch (Op)
	{
	case EOperation::Max:
		return A.IsNonNegative() || B.IsNonNegative();
	case EOperation::Dot:
	case EOperation::Multiply:
		return &A == &B || (A.IsNonNegative() && B.IsNonNegative());
	case EOperation::Append:
	case EOperation::Min:
	case EOperation::Add:
	case EOperation::Divide:
		return A.IsNonNegative() && B.IsNonNegative();
	case EOperation::Fmod:
		return A.IsNonNegative();
	default:
		return false;
	}
}

bool Arithmetic(EOperation Op, const FSample& A, const FSample& B, const FSample* Alpha, FSample& Out)
{
	// The target executes a postorder program. A lerp expands to
	// A + (B - A) * Alpha, with a second visit to the first input.
	// Saturate the cost so unused branches cannot overflow the count.
	const int32 Steps = A.Steps + B.Steps + 2 + (Alpha ? A.Steps + Alpha->Steps + 2 : 0);
	Out.Steps = FMath::Min(Steps, MaxExpressionSteps + 1);
	Out.bDynamic = A.bDynamic || B.bDynamic || (Alpha && Alpha->bDynamic);
	Out.bNonNegative = Out.bDynamic && NonNegativeResult(Op, A, B);
	if (Op == EOperation::Cross)
	{
		if (A.Width != 3 || B.Width != 3)
		{
			return false;
		}
		Out.Width = 3;
		Out.Value.R = A.Value.G * B.Value.B - A.Value.B * B.Value.G;
		Out.Value.G = A.Value.B * B.Value.R - A.Value.R * B.Value.B;
		Out.Value.B = A.Value.R * B.Value.G - A.Value.G * B.Value.R;
		return true;
	}
	if (Op == EOperation::Append)
	{
		Out.Width = A.Width + B.Width;
		if (Out.Width > 4)
		{
			return false;
		}
		for (int32 I = 0; I < Out.Width; ++I)
		{
			Out.Value.Component(I) = I < A.Width ? A.Channel(I) : B.Channel(I - A.Width);
		}
		return true;
	}
	if (Op == EOperation::Dot)
	{
		if (A.Width != B.Width)
		{
			return false;
		}
		Out.Width = 1;
		float Sum = 0.f;
		for (int32 I = 0; I < A.Width; ++I)
		{
			Sum += A.Channel(I) * B.Channel(I);
		}
		Out.Value.R = Sum;
		return true;
	}
	Out.Width = FMath::Max(A.Width, B.Width);
	if ((A.Width != 1 && B.Width != 1 && A.Width != B.Width) || (Op == EOperation::Fmod && A.Width != Out.Width) ||
	    (Alpha && Alpha->Width != 1 && Alpha->Width != Out.Width))
	{
		return false;
	}
	for (int32 I = 0; I < Out.Width; ++I)
	{
		const float X = A.Channel(I), Y = B.Channel(I);
		float& Result = Out.Value.Component(I);
		switch (Op)
		{
		case EOperation::Add:
			Result = X + Y;
			break;
		case EOperation::Subtract:
			Result = X - Y;
			break;
		case EOperation::Multiply:
			Result = X * Y;
			break;
		case EOperation::Divide:
		case EOperation::Fmod:
			// Do not rely on a shader backend's near-zero divisor rule.
			if (FMath::Abs(Y) < 1.e-4f)
			{
				return false;
			}
			Result = Op == EOperation::Fmod ? FMath::Fmod(X, Y) : X / Y;
			break;
		case EOperation::Min:
			Result = FMath::Min(X, Y);
			break;
		case EOperation::Max:
			Result = FMath::Max(X, Y);
			break;
		case EOperation::Lerp:
			Result = FMath::Lerp(X, Y, Alpha->Channel(I));
			break;
		default:
			return false;
		}
	}
	return true;
}

// An outer quality switch can hide one input of an inner switch on
// every device. Check each alternative in the bend and mask graphs,
// including those that no particular permutation can expose at the root.
bool ValidControlWidths(const FProgram& Program, TConstArrayView<FSample> Values)
{
	bool Used[MaxNodes]{};
	int32 Last = INDEX_NONE;
	if (Program.HasBlendInputs())
	{
		Used[Program.Opacity] = Used[Program.AlternateAlpha] = true;
		Last = FMath::Max(Program.Opacity, Program.AlternateAlpha);
	}
	if (Program.HasLightingInputs())
	{
		Used[Program.Opacity] = Used[Program.AlternateLightingAlpha] = true;
		Last = FMath::Max(Last, FMath::Max(Program.Opacity, Program.AlternateLightingAlpha));
	}
	for (int32 Role : {TreeBend, MaskWeights, MaskTarget, MaskSettings})
	{
		const int32 Root = Program.Transforms[Role];
		if (Root != INDEX_NONE)
		{
			Used[Root] = true;
			Last = FMath::Max(Last, Root);
		}
	}
	for (int32 Index = Last; Index >= 0; --Index)
	{
		if (!Used[Index])
		{
			continue;
		}
		const FNode& Node = Program.Nodes[Index];
		const bool bSwitch = Node.Op == EOperation::Feature || Node.Op == EOperation::Quality ||
		                     Node.Op == EOperation::ShadingPath || Node.Op == EOperation::VirtualTexture;
		for (int32 I = 0; I < Arity(Node.Op); ++I)
		{
			const int32 Input = Node.Inputs[I];
			if (Input != INDEX_NONE)
			{
				if (bSwitch && Values[Input].Width != Values[Index].Width)
				{
					return false;
				}
				Used[Input] = true;
			}
		}
	}
	return true;
}

// The preceding graph pass proved all operand indices. Work is linear
// even when many branches share the same expression.
bool Run(const FProgram& Program, const FPermutation& Permutation, FValues& Out, FString& Error)
{
	TArray<FSample, TInlineAllocator<16>> Values;
	Values.Reserve(Program.Nodes.Num());
	int32 NextInput = 0;
	for (const FNode& Node : Program.Nodes)
	{
		FSample Result;
		const auto& Inputs = Node.Inputs;
		const int32 Count = Arity(Node.Op);
		if (Node.Op == EOperation::Feature || Node.Op == EOperation::Quality || Node.Op == EOperation::ShadingPath ||
		    Node.Op == EOperation::VirtualTexture)
		{
			Result = Values[SelectInput(Node, Permutation)];
			++Result.Steps;
		}
		else if (!Count)
		{
			Result.Value = Node.Literal;
			// UE stores all four components but output zero of a vector
			// parameter supplies RGB to the connected expression.
			const bool bBound =
			    Program.NumericInputs.IsValidIndex(NextInput) && Program.NumericInputs[NextInput].Node == Values.Num();
			if (bBound)
			{
				++NextInput;
			}
			Result.bDynamic = bBound;
			Result.Width = Node.Op == EOperation::Scalar ? 1 : Node.Op == EOperation::RGB || bBound ? 3 : 4;
		}
		else if (Count == 1)
		{
			const bool bVectorLeaf = Program.Nodes[Inputs[0]].Op == EOperation::RGBA;
			if (!Unary(Node, Values[Inputs[0]], bVectorLeaf, Result))
			{
				Error = TEXT("Invalid channel selection or unary surface operation.");
				return false;
			}
		}
		else if (!Arithmetic(Node.Op, Values[Inputs[0]], Values[Inputs[1]],
		                     Node.Op == EOperation::Lerp ? &Values[Inputs[2]] : nullptr, Result))
		{
			Error = TEXT("Incompatible surface value widths or undefined arithmetic.");
			return false;
		}
		if (!Result.Valid())
		{
			Error = TEXT("A surface expression has a non-finite result.");
			return false;
		}
		Values.Add(Result);
	}
	if (!ValidControlWidths(Program, Values))
	{
		Error = TEXT("SpeedTree bend or opacity mask switch inputs have different widths.");
		return false;
	}
	for (int32 I = 0; I < TransformRootCount; ++I)
	{
		const int32 Root = Program.Transforms[I];
		if (Root == INDEX_NONE)
		{
			continue;
		}
		const auto& Value = Values[Root];
		const int32 Extra = I == TreeControl && Value.bDynamic ? TreeModeSteps : 0;
		if (Value.Width != 4 || Value.Steps > MaxExpressionSteps - Extra ||
		    (I == TreeControl && !ValidTreeControl(Value.Value)))
		{
			Error = TEXT("Invalid texture coordinate, vertex offset or opacity mask controls.");
			return false;
		}
	}
	// Every atlas input must remain well-typed, including branches
	// hidden by the current feature level or rendering path.
	for (int32 I = 0; I <= Program.Routes[0].Extras.Num(); ++I)
	{
		const auto Atlas = Program.Texture(0, I).Atlas;
		if (!Atlas.IsSet())
		{
			continue;
		}
		const auto& Time = Values[Atlas.Time];
		if (Time.Width != 1 || Time.Steps > MaxExpressionSteps - AtlasSteps)
		{
			Error = TEXT("Curve atlas time must be a bounded scalar expression.");
			return false;
		}
	}
	const FSample& Color = Values[Program.Color];
	if (Color.Width == 2)
	{
		Error = TEXT("Surface color must be a scalar, RGB or RGBA value.");
		return false;
	}
	float Alpha = Color.Width == 4 ? Color.Value.A : 1.f;
	int32 ColorSteps = Color.Steps;
	if (Program.Opacity != INDEX_NONE)
	{
		const FSample& Opacity = Values[Program.Opacity];
		if (Opacity.Width != 1 || (Program.HasBlendInputs() && Values[Program.AlternateAlpha].Width != 1))
		{
			Error = TEXT("Surface alpha inputs must have scalar values.");
			return false;
		}
		// Charge each legal pairing separately. Lit base color uses
		// roughness, while only emission can be paired with a fade.
		ColorSteps += Opacity.Steps + 1;
		Alpha = Opacity.Value.R;
		if (Program.HasLightingInputs())
		{
			const FSample& Other = Values[Program.AlternateColor];
			const FSample& OtherAlpha = Values[Program.AlternateLightingAlpha];
			const FSample& Emission = Program.UsesBaseColor() ? Other : Color;
			if (Other.Width == 2 || OtherAlpha.Width != 1 || Emission.Steps > MaxExpressionSteps - 2)
			{
				Error = TEXT("Invalid alternate color or lighting alpha expression.");
				return false;
			}
			ColorSteps = FMath::Max(ColorSteps, Other.Steps + OtherAlpha.Steps + 1);
		}
		if (Program.HasBlendInputs())
		{
			const int32 Emission = Program.UsesBaseColor() ? Program.AlternateColor : Program.Color;
			ColorSteps = FMath::Max(ColorSteps, Values[Emission].Steps + Values[Program.AlternateAlpha].Steps + 1);
		}
	}
	if ((ColorSteps > MaxExpressionSteps ||
	     (Program.Kind == EKind::Lit && Values[Program.Roughness].Steps > MaxExpressionSteps)) &&
	    (HasInputs(Program) || UsesTint(Program.Kind)))
	{
		Error = TEXT("Surface expressions exceed the supported number of preshader steps.");
		return false;
	}
	Out.Roughness = 0.5f;
	if (Program.Kind == EKind::Lit)
	{
		const FSample& Roughness = Values[Program.Roughness];
		if (Roughness.Width != 1)
		{
			Error = TEXT("Surface roughness must have a scalar value.");
			return false;
		}
		Out.Roughness = Roughness.Value.R;
	}
	Out.Color = FLinearColor(Color.Channel(0), Color.Channel(1), Color.Channel(2), Alpha);
	return true;
}

bool ValidAtlases(const FProgram& Program)
{
	if (Program.BaseUsesAtlas() != Program.Atlas.IsSet())
	{
		return false;
	}
	for (int32 Role = 0; Role < TextureRoleCount; ++Role)
	{
		for (int32 I = 0; I <= Program.Routes[Role].Extras.Num(); ++I)
		{
			const auto Binding = Program.Texture(Role, I);
			const auto& Atlas = Binding.Atlas;
			if (Atlas == FAtlasInput{})
			{
				continue;
			}
			if (Role || Binding.bVirtual || !Binding.Parameter.IsEmpty() || Program.Kind != EKind::AdditiveTexture ||
			    !Atlas.IsSet() || Atlas.Height > Texture::MaxEdge || !Program.Nodes.IsValidIndex(Atlas.Time) ||
			    !Program.Nodes.IsValidIndex(Atlas.Row))
			{
				return false;
			}
			const FNode& Row = Program.Nodes[Atlas.Row];
			const float Index = Row.Literal.R;
			if (Row.Op != EOperation::Scalar || !(Index >= 0 && Index < Atlas.Height) ||
			    Index != FMath::FloorToFloat(Index) ||
			    !Program.NumericInputs.ContainsByPredicate([&Atlas](const FNumericInput& Input)
			                                               { return Input.Node == Atlas.Row; }))
			{
				return false;
			}
		}
	}
	return true;
}

// Only the XY values of motion and loop controls can depend on an
// instance. Check every switch input, including hidden flags.
// ValidGraph already proved the operand indices.
bool ValidPanControls(const FProgram& Program, bool bSettings)
{
	const auto RootAt = [&](int32 Pan, int32 Role)
	{ return Program.Transforms[bSettings ? PanSettingsIndex(Pan, Role) : PanMotionIndex(Pan, Role)]; };
	bool bUsed = false;
	for (int32 Pan = 0; Pan < MaxUVPans; ++Pan)
	{
		for (int32 Role = 0; Role < TextureRoleCount; ++Role)
		{
			bUsed |= RootAt(Pan, Role) != INDEX_NONE;
		}
	}
	if (!bUsed)
	{
		return true;
	}
	const auto ValidPair = [bSettings](float Z, float W)
	{
		if (W != 0.f && W != 1.f)
		{
			return false;
		}
		// A shader may evaluate both branches of a select. Pass a unit
		// divisor when looping is off and reject subnormal periods.
		if (bSettings)
		{
			return W == 0.f ? Z == 1.f : FMath::IsFinite(Z) && Z >= FLT_MIN;
		}
		return Z == 0.f || Z == 1.f;
	};
	enum class EShape : uint8
	{
		Other,
		Literal,
		Pair,
		Vector
	};
	EShape Shapes[MaxNodes]{};
	int32 Parameter = 0;
	for (int32 Index = 0; Index < Program.Nodes.Num(); ++Index)
	{
		if (Program.NumericInputs.IsValidIndex(Parameter) && Program.NumericInputs[Parameter].Node == Index)
		{
			++Parameter;
			continue;
		}
		const auto& Node = Program.Nodes[Index];
		const int32 A = Node.Inputs[0], B = Node.Inputs[1];
		if (Node.Op == EOperation::Scalar)
		{
			Shapes[Index] = EShape::Literal;
		}
		else if (Node.Op == EOperation::RGBA && ValidPair(Node.Literal.B, Node.Literal.A))
		{
			Shapes[Index] = EShape::Vector;
		}
		else if (Node.Op == EOperation::Append)
		{
			if (Shapes[B] == EShape::Pair)
			{
				Shapes[Index] = EShape::Vector;
			}
			else if (Shapes[A] == EShape::Literal && Shapes[B] == EShape::Literal &&
			         ValidPair(Program.Nodes[A].Literal.R, Program.Nodes[B].Literal.R))
			{
				Shapes[Index] = EShape::Pair;
			}
		}
		else if (Node.Op == EOperation::Feature || Node.Op == EOperation::Quality ||
		         Node.Op == EOperation::ShadingPath || Node.Op == EOperation::VirtualTexture)
		{
			if (Shapes[A] != EShape::Vector && Shapes[A] != EShape::Pair)
			{
				continue;
			}
			Shapes[Index] = Shapes[A];
			for (int32 I = 1; I < Arity(Node.Op); ++I)
			{
				const int32 Input = Node.Inputs[I];
				if (Input != INDEX_NONE && Shapes[Input] != Shapes[A])
				{
					Shapes[Index] = EShape::Other;
					break;
				}
			}
		}
	}
	for (int32 Pan = 0; Pan < MaxUVPans; ++Pan)
	{
		for (int32 Role = 0; Role < TextureRoleCount; ++Role)
		{
			const int32 Root = RootAt(Pan, Role);
			if (Root != INDEX_NONE && Shapes[Root] != EShape::Vector)
			{
				return false;
			}
		}
	}
	return true;
}

// Check all branches, including those hidden on the authoring device.
// Only scalar parameters can override a mode. Previous-frame selection
// and the distinction between absent and zero bend are compile-time data.
bool ValidTree(const FProgram& Program)
{
	const int32 Tree = Program.Transforms[TreeControl];
	const int32 Bend = Program.Transforms[TreeBend];
	const int32 Facing = Program.Transforms[TreeFacing];
	if (Tree == INDEX_NONE)
	{
		return Bend == INDEX_NONE && Facing == INDEX_NONE;
	}
	enum EShape : uint16
	{
		Geometry = 1,
		Wind = 2,
		Lod = 4,
		Velocity = 8,
		Connected = 16,
		GeometryWind = 32,
		LodVelocity = 64,
		Modes = 128,
		Bending = 256,
		Threshold = 512
	};
	uint16 Shapes[MaxNodes]{};
	int32 Parameter = 0;
	for (int32 I = 0; I <= FMath::Max(FMath::Max(Tree, Bend), Facing); ++I)
	{
		const bool bBound = Program.NumericInputs.IsValidIndex(Parameter) && Program.NumericInputs[Parameter].Node == I;
		Parameter += int32(bBound);
		const FNode& Node = Program.Nodes[I];
		uint16& Flags = Shapes[I];
		if (Node.Op == EOperation::Scalar)
		{
			const float Value = Node.Literal.R;
			Flags |= ValidTreeChoice(Value, 4.f) ? Geometry : 0;
			Flags |= ValidTreeChoice(Value, 6.f) ? Wind : 0;
			Flags |= ValidTreeChoice(Value, 1.f) ? Lod : 0;
			if (!bBound && (Flags & Lod))
			{
				Flags |= Velocity;
				Flags |= Value == 1.f ? Connected : 0;
			}
		}
		else if (!bBound && Node.Op == EOperation::RGBA)
		{
			Flags |= ValidTreeControl(Node.Literal) ? Modes : 0;
			Flags |= Node.Literal == DefaultTransform(TreeBend) ? Bending : 0;
			if (ValidTreeThreshold(Node.Literal.R) && Node.Literal.G == 0.f && Node.Literal.B == 0.f &&
			    Node.Literal.A == 0.f)
			{
				Flags |= Threshold;
			}
		}
		else if (Node.Op == EOperation::Append)
		{
			const uint16 A = Shapes[Node.Inputs[0]];
			const uint16 B = Shapes[Node.Inputs[1]];
			Flags |= (A & Geometry) && (B & Wind) ? GeometryWind : 0;
			Flags |= (A & Lod) && (B & Velocity) ? LodVelocity : 0;
			Flags |= (A & GeometryWind) && (B & LodVelocity) ? Modes : 0;
			// Run also validates the RGB width and the expression budget.
			Flags |= (B & Connected) ? Bending : 0;
		}
		else if (Node.Op == EOperation::Feature || Node.Op == EOperation::Quality ||
		         Node.Op == EOperation::ShadingPath || Node.Op == EOperation::VirtualTexture)
		{
			Flags = Shapes[Node.Inputs[0]];
			for (int32 J = 1; J < Arity(Node.Op); ++J)
			{
				const int32 Input = Node.Inputs[J];
				if (Input != INDEX_NONE)
				{
					Flags &= Shapes[Input];
				}
			}
		}
	}
	return (Shapes[Tree] & Modes) && (Bend == INDEX_NONE || (Shapes[Bend] & Bending)) &&
	       (Facing == INDEX_NONE || (Shapes[Facing] & Threshold));
}

bool ValidateExpressions(const FProgram& Program, FString& Error)
{
	if (!ValidGraph(Program))
	{
		Error = TEXT("Invalid surface output or expression dependency.");
		return false;
	}
	if (!ValidTree(Program))
	{
		Error = TEXT("Invalid SpeedTree mode, velocity, extra bend or billboard threshold.");
		return false;
	}
	if (!ValidPanControls(Program, false) || !ValidPanControls(Program, true))
	{
		Error = TEXT("Invalid panner clock flags or loop period.");
		return false;
	}
	return true;
}

bool Validate(const FProgram& Program, FString& Error)
{
	const bool bLibrary = Program.Template.Num() == SurfaceSelectorSize;
	const auto* Recipe = bLibrary ? LibrarySurface(Program) : nullptr;
	const bool bTemplate = bLibrary ? Recipe && !(Program.DeclaredFlags() & (TransformedSampler | TreeSampler)) &&
	                                      Recipe->SupportsSamplerMask(Program.DeclaredFlags() & ~GraphFlags) &&
	                                      UsesTint(Program.Kind) && Program.Opacity != INDEX_NONE &&
	                                      Recipe->bHasTexture == (Program.Kind == EKind::AdditiveTexture)
	                                : ValidTemplate(Program.Template, Program.Kind);
	if (!bTemplate || !ValidMaps(Program, Recipe) || !ValidAtlases(Program) || !ValidBindings(Program))
	{
		Error = TEXT("Invalid surface template or parameter bindings.");
		return false;
	}
	if (Program.Kind == EKind::UnlitTexture)
	{
		if (!Program.Nodes.IsEmpty() || Program.Color != INDEX_NONE || Program.Roughness != INDEX_NONE ||
		    !ValidTexturePath(Program.TexturePath))
		{
			Error = TEXT("Invalid direct surface texture binding.");
			return false;
		}
		return true;
	}
	if (!ValidateExpressions(Program, Error))
	{
		return false;
	}
	FValues Values;
	if (Program.Kind == EKind::AdditiveTexture && Program.Opacity == INDEX_NONE)
	{
		// The single tint has no quality or feature-level branches.
		return Run(Program, {}, Values, Error);
	}
	const bool bRenderer = NeedsRenderer(Program);
	// Validate defaults on their own and both rendering modes at each
	// feature level. A user's current quality cannot hide a bad branch.
	for (int32 Feature = 0; Feature <= 3; ++Feature)
	{
		for (int32 Quality = 0; Quality <= 4; ++Quality)
		{
			for (int32 Virtual = 0; Virtual <= int32(bRenderer); ++Virtual)
			{
				const bool bVirtual = Virtual != 0;
				if (!Run(Program, {Feature, Quality, 0, bVirtual}, Values, Error))
				{
					return false;
				}
				if (bRenderer && Feature != 0)
				{
					const int32 Level = Quality == 0 ? 4 : Quality - 1;
					if (!Run(Program, FPermutation::ForDevice(Feature, Level, false, bVirtual), Values, Error) ||
					    !Run(Program, FPermutation::ForDevice(Feature, Level, true, bVirtual), Values, Error))
					{
						return false;
					}
				}
			}
		}
	}
	return true;
}
} // namespace

bool Encode(const FProgram& Program, FResourceSlot& Out, FString& Error)
{
	if (!Validate(Program, Error))
	{
		return false;
	}
	FResourceSlot Slot;
	Slot.Kind = TEXT("Material");
	FMemoryWriter Writer(Slot.Input, true);
	uint8 Tag = Program.bStaticInstance ? SurfaceInstanceTag : SurfaceTag;
	uint8 Kind = static_cast<uint8>(Program.Kind);
	int32 Size = Program.Template.Num();
	Writer << Tag << Kind << Size;
	Writer.Serialize(const_cast<uint8*>(Program.Template.GetData()), Size);
	if (!WriteSymbol(Writer, Program.ColorParameter) || !WriteSymbol(Writer, Program.RoughnessParameter) ||
	    !WriteSymbol(Writer, Program.TextureParameter))
	{
		Error = TEXT("Cannot encode material parameter names.");
		return false;
	}
	if (Program.Kind == EKind::UnlitTexture || Program.Kind == EKind::AdditiveTexture)
	{
		if (!WriteSymbol(Writer, Program.TexturePath) ||
		    (Size == SurfaceSelectorSize && (!WriteMaps(Writer, Program) || !WriteTextureRoutes(Writer, Program))))
		{
			Error = TEXT("Cannot encode the material texture binding.");
			return false;
		}
	}

	if (Program.BaseUsesAtlas())
	{
		auto Atlas = Program.Atlas;
		TransferAtlas(Writer, Atlas);
	}
	if (Size == SurfaceSelectorSize && Program.Kind == EKind::AdditiveTexture)
	{
		for (int32 Root : Program.Transforms)
		{
			Writer << Root;
		}
	}
	if (const auto* Recipe = LibrarySurface(Program); Recipe && Recipe->Blend == ESurfaceBlend::Masked)
	{
		float Clip = Program.ClipValue;
		Writer << Clip;
	}
	if (Program.HasLightingInputs())
	{
		int32 ColorRoot = Program.AlternateColor;
		int32 AlphaRoot = Program.AlternateLightingAlpha;
		Writer << ColorRoot << AlphaRoot;
	}
	if (Program.HasBlendInputs())
	{
		int32 Alternate = Program.AlternateAlpha;
		Writer << Alternate;
	}
	int32 InputCount = Program.NumericInputs.Num();
	Writer << InputCount;
	for (const FNumericInput& Input : Program.NumericInputs)
	{
		int32 Node = Input.Node;
		Writer << Node;
		if (!WriteSymbol(Writer, Input.Name))
		{
			Error = TEXT("Cannot encode a numeric surface input.");
			return false;
		}
	}
	int32 Color = Program.Color, Roughness = Program.Roughness, Opacity = Program.Opacity, Count = Program.Nodes.Num();
	Writer << Color << Roughness << Opacity << Count;
	for (FNode Node : Program.Nodes)
	{
		if (!TransferNode(Writer, Node))
		{
			Error = TEXT("Failed to encode a portable surface operation.");
			return false;
		}
	}
	if (Writer.IsError() || Writer.Tell() > MaxSurfaceBytes)
	{
		Error = TEXT("Failed to encode a portable surface.");
		return false;
	}
	Out = MoveTemp(Slot);
	return true;
}

bool Decode(const FResourceSlot& Slot, FProgram& Out, FString& Error)
{
	if (!IsSurface(Slot) || !Slot.Dependencies.IsEmpty() || Slot.Input.Num() > MaxSurfaceBytes)
	{
		Error = TEXT("Invalid portable surface envelope.");
		return false;
	}
	FMemoryReader Reader(Slot.Input, true);
	uint8 Tag = 0, Kind = 0;
	int32 Size = 0;
	Reader << Tag << Kind << Size;
	if (Reader.IsError() || Kind > static_cast<uint8>(EKind::SolidColor) || Size <= 0 || Size > MaxTemplateBytes ||
	    Size > Reader.TotalSize() - Reader.Tell())
	{
		Error = TEXT("Invalid portable surface kind or template length.");
		return false;
	}
	FProgram Program;
	Program.bStaticInstance = Tag == SurfaceInstanceTag;
	Program.Kind = static_cast<EKind>(Kind);
	Program.Template.SetNumUninitialized(Size);
	Reader.Serialize(Program.Template.GetData(), Size);
	if (!ReadSymbol(Reader, Program.ColorParameter) || !ReadSymbol(Reader, Program.RoughnessParameter) ||
	    !ReadSymbol(Reader, Program.TextureParameter))
	{
		Error = TEXT("Invalid named surface bindings.");
		return false;
	}
	if (Program.Kind == EKind::UnlitTexture || Program.Kind == EKind::AdditiveTexture)
	{
		if (!ReadSymbol(Reader, Program.TexturePath, true) ||
		    (Size == SurfaceSelectorSize && (!ReadMaps(Reader, Program) || !ReadTextureRoutes(Reader, Program))))
		{
			Error = TEXT("Invalid portable surface texture binding.");
			return false;
		}
	}
	if (Program.BaseUsesAtlas())
	{
		TransferAtlas(Reader, Program.Atlas);
	}
	if (Size == SurfaceSelectorSize && Program.Kind == EKind::AdditiveTexture)
	{
		for (int32& Root : Program.Transforms)
		{
			Reader << Root;
		}
	}
	if (const auto* Recipe = LibrarySurface(Program); Recipe && Recipe->Blend == ESurfaceBlend::Masked)
	{
		Reader << Program.ClipValue;
		if (Reader.IsError() || !ValidMaskClip(Program.ClipValue))
		{
			Error = TEXT("Invalid opacity mask clip value.");
			return false;
		}
	}
	if (Program.HasLightingInputs())
	{
		Reader << Program.AlternateColor << Program.AlternateLightingAlpha;
	}
	if (Program.HasBlendInputs())
	{
		Reader << Program.AlternateAlpha;
	}
	int32 InputCount = 0;
	Reader << InputCount;
	if (Reader.IsError() || InputCount < 0 || InputCount > MaxNumericInputs ||
	    InputCount * 9 + 16 > Reader.TotalSize() - Reader.Tell())
	{
		Error = TEXT("Invalid numeric surface input count.");
		return false;
	}
	Program.NumericInputs.Reserve(InputCount);
	for (int32 I = 0; I < InputCount; ++I)
	{
		FNumericInput& Input = Program.NumericInputs.AddDefaulted_GetRef();
		Reader << Input.Node;
		if (Reader.IsError() || !ReadSymbol(Reader, Input.Name) || Input.Name.IsEmpty())
		{
			Error = TEXT("Invalid numeric surface input name.");
			return false;
		}
	}
	int32 Count = 0;
	Reader << Program.Color << Program.Roughness << Program.Opacity << Count;
	if (Reader.IsError() || Count < 0 || Count > MaxNodes || Count * 5 > Reader.TotalSize() - Reader.Tell())
	{
		Error = TEXT("Invalid portable surface expression count.");
		return false;
	}
	Program.Nodes.Reserve(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		if (!TransferNode(Reader, Program.Nodes.AddDefaulted_GetRef()))
		{
			Error = TEXT("Unknown or truncated surface expression.");
			return false;
		}
	}
	if (Reader.IsError() || Reader.Tell() != Reader.TotalSize())
	{
		Error = TEXT("Truncated or trailing data in surface expression stream.");
		return false;
	}
	if (!Validate(Program, Error))
	{
		return false;
	}
	Out = MoveTemp(Program);
	return true;
}

bool BuildSurfaceInstance(const FResourceSlot& Slot, ESurfaceBlend Blend, bool bLit, bool bTwoSided, float ClipValue,
                          FResourceSlot& Out, FString& Error)
{
	FProgram Program;
	if (!Decode(Slot, Program, Error))
	{
		return false;
	}
	const auto* Recipe = LibrarySurface(Program);
	if (Program.bStaticInstance || !Recipe || !ValidMaskClip(ClipValue))
	{
		Error = TEXT("Static overrides require a supported library surface and a valid mask threshold.");
		return false;
	}
	const auto& Active = *TextureSurface(Program.Template[0]);
	if (bLit != Active.bLit && !Program.HasLightingInputs())
	{
		Error = TEXT("The surface has no alternate shading model inputs.");
		return false;
	}
	FTextureSurface Requested = Active;
	Requested.bLit = bLit;
	const uint8 Id = SurfacePermutation(Requested, Blend, bTwoSided, Program.DeclaredFlags());
	if (!Id)
	{
		Error = TEXT("No matching shading model, blend mode and culling state for these material inputs.");
		return false;
	}

	// Restore the unlit coverage lane before changing shading models.
	// A translucent child then selects its own fade expression.
	if (UsesOpacity(Active.Blend))
	{
		Swap(Program.Opacity, Program.AlternateAlpha);
	}
	if (bLit != Active.bLit)
	{
		Swap(Program.Color, Program.AlternateColor);
		Swap(Program.Opacity, Program.AlternateLightingAlpha);
	}
	if (UsesOpacity(Blend))
	{
		Swap(Program.Opacity, Program.AlternateAlpha);
	}
	uint16 Flags = Program.DeclaredFlags() & ~InactiveMask;
	const bool bKeepMask =
	    Blend != ESurfaceBlend::Masked && (Recipe->Blend == ESurfaceBlend::Masked || ClipValue != DefaultMaskClip);
	if (bKeepMask)
	{
		Flags |= InactiveMask;
	}
	if ((Blend == ESurfaceBlend::Masked || bKeepMask) && Recipe->Blend != ESurfaceBlend::Masked)
	{
		// The source has no authored mask. UE defaults to one.
		if (Recipe->bHasTexture)
		{
			// Zero gain and unit bias keep coverage independent of texture alpha.
			FNode Constant;
			Constant.Op = EOperation::RGBA;
			Constant.Literal = FLinearColor(0.f, 0.f, 0.f, 1.f);
			Program.Transforms[MaskSettings] = Program.Nodes.Add(Constant);
		}
		else
		{
			// An unlit solid uses the tint's fourth component directly.
			const int32 Alpha = bLit && Program.HasLightingInputs() ? Program.AlternateLightingAlpha
			                    : UsesOpacity(Blend)                ? Program.AlternateAlpha
			                                                        : Program.Opacity;
			if (!FullCoverage(Program, Alpha))
			{
				Error = TEXT("A solid opaque surface without a mask must have constant full coverage.");
				return false;
			}
		}
	}
	uint8 Selector[SurfaceSelectorSize];
	WriteSurfaceSelector(Id, Flags, Selector);
	Program.Template.Reset();
	Program.Template.Append(Selector, UE_ARRAY_COUNT(Selector));
	Program.bStaticInstance = true;
	Program.ClipValue = ClipValue;
	return Encode(Program, Out, Error);
}

bool Evaluate(const FProgram& Program, const FTarget& Target, int32 QualityLevel, FValues& Out, FString& Error)
{
	const auto Permutation = Target.Permutation(QualityLevel);
	if (!Permutation.Feature || !ValidMaps(Program, LibrarySurface(Program)) || !ValidAtlases(Program) ||
	    !ValidBindings(Program))
	{
		Error = TEXT("The requested surface permutation cannot be evaluated.");
		return false;
	}
	return ValidateExpressions(Program, Error) && Run(Program, Permutation, Out, Error);
}
} // namespace ModContent::SurfaceIR
