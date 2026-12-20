// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceProgram.cpp
 * @brief Checks and evaluates portable uniform surface expressions.
 */
#include "Material/ModSurfaceProgram.h"
#include "Material/ModTextureSurfaces.h"
#include "Containers/Set.h"

#include "Containers/StringConv.h"
#include "Misc/PackageName.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent::SurfaceIR
{
namespace
{
constexpr int32 MaxTemplateBytes = 1024;
constexpr int32 MaxPathBytes = 4 * NAME_SIZE;
constexpr int32 MaxProgramBytes = MaxTemplateBytes + 18 + MaxNodes * 21;
constexpr int32 MaxNamedBytes = MaxProgramBytes + 3 * (4 + MaxPathBytes);
constexpr int32 MaxExpressionBytes = MaxNamedBytes + 2 * sizeof(int32);
constexpr int32 MaxMultiInputBytes = MaxProgramBytes + 4 + MaxNumericInputs * (8 + MaxPathBytes);
// A v11 graph replaces the roughness index with opacity and adds
// length-prefixed symbols for the optional texture name and its path.
constexpr int32 MaxAdditiveGraphBytes = MaxMultiInputBytes + 2 * (4 + MaxPathBytes);
constexpr int32 MaxTextureSwitchBytes = 1024 * 1024;
constexpr int32 MaxLibraryBytes = MaxAdditiveGraphBytes + 12 + 4 * (4 + MaxPathBytes);

// Header, template, four symbol lengths, three nonempty symbols at most and RGBA.
constexpr int32 MaxAdditiveBytes = 6 + MaxTemplateBytes + 4 * sizeof(int32) + 3 * MaxPathBytes + 4 * sizeof(float);

bool HasInputs(const FProgram& Program)
{
	return Program.VectorInput != INDEX_NONE || Program.ScalarInput != INDEX_NONE || !Program.NumericInputs.IsEmpty();
}

// The plugin library uses the same two uniform roots as v11.
// Other graphs use the earliest revision covering their operations.
// Graph validation rejects oversized programs and unknown opcodes.
uint32 RequiredGraphVersion(const FProgram& Program)
{
	if (Program.HasTextureSwitch())
	{
		return TextureSwitchVersion;
	}
	if (Program.Nodes.Num() <= MaxNodes &&
	    Program.Nodes.ContainsByPredicate([](const FNode& Node) { return Node.Op == EOperation::ShadingPath; }))
	{
		return ShadingPathVersion;
	}
	if (Program.Kind == EKind::SolidColor)
	{
		return SolidSurfaceVersion;
	}
	if (Program.Kind == EKind::AdditiveTexture && Program.Opacity != INDEX_NONE)
	{
		return Program.Template.Num() == 1 ? TextureSurfaceVersion : AdditiveGraphVersion;
	}
	uint32 Required = 0;
	if (Program.Nodes.Num() <= MaxNodes)
	{
		for (const FNode& Node : Program.Nodes)
		{
			if (Node.Op > EOperation::Dot)
			{
				return MathVersion;
			}
			if (Node.Op > EOperation::Quality)
			{
				Required = ExtendedVersion;
			}
		}
	}
	return Required;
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

bool HasCustomNames(const FProgram& Program)
{
	return (!Program.ColorParameter.IsEmpty() &&
	        !Program.ColorParameter.Equals(TEXT("Color"), ESearchCase::IgnoreCase)) ||
	       (!Program.RoughnessParameter.IsEmpty() &&
	        !Program.RoughnessParameter.Equals(TEXT("Roughness"), ESearchCase::IgnoreCase)) ||
	       (!Program.TextureParameter.IsEmpty() &&
	        !Program.TextureParameter.Equals(TEXT("Texture"), ESearchCase::IgnoreCase));
}

bool ValidNumericInputs(const FProgram& Program, bool bAllowSmallTable)
{
	if (Program.NumericInputs.Num() > MaxNumericInputs || !Program.ColorParameter.IsEmpty() ||
	    !Program.RoughnessParameter.IsEmpty() || Program.VectorInput != INDEX_NONE || Program.ScalarInput != INDEX_NONE)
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
	int32 Vectors = 0;
	int32 Scalars = 0;
	for (const FNumericInput& Input : Program.NumericInputs)
	{
		if (Input.Node <= Previous || !Program.Nodes.IsValidIndex(Input.Node) || Input.Name.IsEmpty() ||
		    !ValidParameter(Input.Name) || (bAdditive && Input.Name.Equals(Sample, ESearchCase::IgnoreCase)))
		{
			return false;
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
		if (Node.Op == EOperation::Scalar)
		{
			++Scalars;
		}
		else if (Node.Op == EOperation::RGBA && FMath::IsFinite(Node.Literal.A))
		{
			++Vectors;
		}
		else
		{
			return false;
		}
	}
	// The v7 table is reserved for inputs that v6 cannot express.
	return bAllowSmallTable || Scalars > 1 || Vectors > 1 || (Program.Kind == EKind::UnlitColor && Scalars > 0);
}

bool ValidBindings(const FProgram& Program, bool bAllowSmallTable)
{
	if ((Program.Opacity != INDEX_NONE && !UsesTint(Program.Kind)) ||
	    (Program.Kind == EKind::SolidColor && Program.Opacity == INDEX_NONE))
	{
		return false;
	}
	if (bAllowSmallTable || !Program.NumericInputs.IsEmpty())
	{
		return ValidNumericInputs(Program, bAllowSmallTable);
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
	const bool bInputs = HasInputs(Program);
	if (!Program.TextureParameter.IsEmpty() ||
	    (bInputs && (Program.ColorParameter.IsEmpty() != (Program.VectorInput == INDEX_NONE) ||
	                 Program.RoughnessParameter.IsEmpty() != (Program.ScalarInput == INDEX_NONE))))
	{
		return false;
	}
	const int32 Vector = bInputs ? Program.VectorInput : Program.Color;
	const int32 Scalar = bInputs ? Program.ScalarInput : Program.Roughness;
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
	return Program.Template.Num() == 1 ? TextureSurface(Program.Template[0]) : nullptr;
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
	const bool Enabled[] = {true, Recipe.bNormal, Recipe.bORM};
	const TCHAR* Fallback[] = {TEXT("LinearColor"), TEXT("UMF_Normal"), TEXT("UMF_Masks")};
	TMap<FString, int32> Textures;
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
			const int32 Key = Role * MaxTextureBindings + Binding.Index;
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
				if (Literals.Contains(Binding.Path))
				{
					return false;
				}
				Literals.Add(Binding.Path);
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

bool ValidMaps(const FProgram& Program, const FTextureSurface* Recipe)
{
	for (const auto& Route : Program.Routes)
	{
		if (!Route.Choice.Canonical(Route.Extras.Num()))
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
	const int32 Count = 1 + int32(bNormal) + int32(bORM);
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
	if (!Check(Program.Normal, bNormal, TEXT("UMF_Normal")) || !Check(Program.ORM, bORM, TEXT("UMF_Masks")))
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
	return (!Recipe->bNormal || Write(Program.Normal)) && (!Recipe->bORM || Write(Program.ORM));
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
	return (!Recipe->bNormal || Read(Program.Normal)) && (!Recipe->bORM || Read(Program.ORM)) && !Reader.IsError();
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
		FTextureChoice Choice = Route.Choice;
		Writer.Serialize(Choice.Slots, sizeof(Choice.Slots));
		for (const auto& Binding : Route.Extras)
		{
			int32 Index = Binding.Index;
			Writer << Index;
			if (!WriteSymbol(Writer, Binding.Path) || !WriteSymbol(Writer, Binding.Parameter) ||
			    Writer.Tell() > MaxTextureSwitchBytes)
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
		Reader.Serialize(Route.Choice.Slots, sizeof(Route.Choice.Slots));
		if (Reader.IsError() || !Route.Choice.Canonical(Count) || Count * 12 > Reader.TotalSize() - Reader.Tell())
		{
			return false;
		}
		Route.Extras.Reserve(Count);
		for (int32 I = 0; I < Count; ++I)
		{
			auto& Binding = Route.Extras.AddDefaulted_GetRef();
			Reader << Binding.Index;
			if (!ReadSymbol(Reader, Binding.Path, true) || !ReadSymbol(Reader, Binding.Parameter))
			{
				return false;
			}
		}
	}
	return !Reader.IsError() && Program.HasTextureSwitch();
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

	// UE 5.6 v2 bindings use the surface domain. Only the additive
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
		// The v8 stream contains exactly one literal and no graph edges.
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
	if (bLit || bAdditive)
	{
		Used[bLit ? Program.Roughness : Program.Opacity] = true;
	}
	for (int32 Index = Nodes.Num() - 1; Index >= 0; --Index)
	{
		const FNode& Node = Nodes[Index];
		const bool bSwitch =
		    Node.Op == EOperation::Feature || Node.Op == EOperation::Quality || Node.Op == EOperation::ShadingPath;
		const int32 Count = Arity(Node.Op);
		if (Count < 0 || !Used[Index] || (Node.Op == EOperation::Channels) != (Node.Channels != 0))
		{
			return false;
		}
		// Keep v11 author-side validation lossless. An extra edge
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
			if (I && bSwitch && Input == INDEX_NONE)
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
		bool bIndirect = Program.Color == Program.ScalarInput;
		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			const FNode& Node = Nodes[Index];
			Dynamic[Index] |= Index == Program.VectorInput || Index == Program.ScalarInput;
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
					bIndirect = true;
				}
			}
		}
		// Direct global outputs already have canonical v3-v5 encodings.
		return bIndirect || !Program.NumericInputs.IsEmpty();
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
		if (Node.Op == EOperation::Feature || Node.Op == EOperation::Quality || Node.Op == EOperation::ShadingPath)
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
			const bool bVector = Values.Num() == Program.VectorInput || bBound;
			Result.bDynamic = bVector || Values.Num() == Program.ScalarInput;
			Result.Width = Node.Op == EOperation::Scalar ? 1 : Node.Op == EOperation::RGB || bVector ? 3 : 4;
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
		if (Opacity.Width != 1)
		{
			Error = TEXT("Additive opacity must have a scalar value.");
			return false;
		}
		// One preshader expands both roots and appends alpha. Shared
		// dependencies are evaluated once per visit in the native code.
		ColorSteps += Opacity.Steps + 1;
		Alpha = Opacity.Value.R;
	}
	if ((ColorSteps > MaxExpressionSteps ||
	     (Program.Kind == EKind::Lit && Values[Program.Roughness].Steps > MaxExpressionSteps)) &&
	    (HasInputs(Program) || RequiredGraphVersion(Program) != 0))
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

bool Validate(const FProgram& Program, bool bAllowSmallTable, FString& Error)
{
	const uint32 Revision = RequiredGraphVersion(Program);
	const bool bLibrary = IsLibraryVersion(Revision);
	const auto* Recipe = bLibrary ? LibrarySurface(Program) : nullptr;
	const bool bTemplate = bLibrary ? Recipe && UsesTint(Program.Kind) && Program.Opacity != INDEX_NONE &&
	                                      Recipe->bHasTexture == (Program.Kind == EKind::AdditiveTexture)
	                                : ValidTemplate(Program.Template, Program.Kind);
	if (!bTemplate || !ValidMaps(Program, Recipe) || !ValidBindings(Program, bAllowSmallTable))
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
	if (!ValidGraph(Program))
	{
		Error = TEXT("Invalid surface output or expression dependency.");
		return false;
	}
	FValues Values;
	if (Program.Kind == EKind::AdditiveTexture && Program.Opacity == INDEX_NONE)
	{
		// The single tint has no quality or feature-level branches.
		return Run(Program, {}, Values, Error);
	}
	// Validate defaults on their own and both rendering modes at each
	// feature level. A user's current quality cannot hide a bad branch.
	for (int32 Feature = 0; Feature <= 3; ++Feature)
	{
		for (int32 Quality = 0; Quality <= 4; ++Quality)
		{
			if (!Run(Program, {Feature, Quality, 0}, Values, Error))
			{
				return false;
			}
			if ((Revision == ShadingPathVersion || Revision == TextureSwitchVersion) && Feature != 0)
			{
				const int32 Level = Quality == 0 ? 4 : Quality - 1;
				if (!Run(Program, FPermutation::ForDevice(Feature, Level, false), Values, Error) ||
				    !Run(Program, FPermutation::ForDevice(Feature, Level, true), Values, Error))
				{
					return false;
				}
			}
		}
	}
	return true;
}
} // namespace

bool Encode(const FProgram& Program, FResourceSlot& Out, FString& Error)
{
	const uint32 GraphVersion = RequiredGraphVersion(Program);
	if (!Validate(Program, GraphVersion != 0, Error))
	{
		return false;
	}
	FResourceSlot Slot;
	Slot.Kind = TEXT("Material");
	Slot.Version = GraphVersion                             ? GraphVersion
	               : Program.Kind == EKind::AdditiveTexture ? AdditiveVersion
	               : !Program.NumericInputs.IsEmpty()       ? MultiInputVersion
	               : HasInputs(Program)                     ? ExpressionVersion
	               : HasCustomNames(Program)                ? NamedVersion
	               : Program.Kind == EKind::Lit             ? Version
	                                                        : UnlitVersion;
	FMemoryWriter Writer(Slot.Input, true);
	uint8 Base = 0;
	int32 Size = Program.Template.Num();
	Writer << Base;
	if (Slot.Version != Version)
	{
		uint8 Kind = static_cast<uint8>(Program.Kind);
		Writer << Kind;
	}
	Writer << Size;
	Writer.Serialize(const_cast<uint8*>(Program.Template.GetData()), Size);
	if ((Slot.Version == NamedVersion || Slot.Version == ExpressionVersion || Slot.Version == AdditiveVersion) &&
	    (!WriteSymbol(Writer, Program.ColorParameter) || !WriteSymbol(Writer, Program.RoughnessParameter) ||
	     !WriteSymbol(Writer, Program.TextureParameter)))
	{
		Error = TEXT("Cannot encode material parameter names.");
		return false;
	}
	if (Program.Kind == EKind::UnlitTexture || Program.Kind == EKind::AdditiveTexture)
	{
		// A tinted sample has one optional name. Its numeric parameters
		// follow the texture path in the same table used by v7 and v9+.
		if ((IsTintGraph(Slot.Version) && !WriteSymbol(Writer, Program.TextureParameter)) ||
		    !WriteSymbol(Writer, Program.TexturePath) ||
		    (IsLibraryVersion(Slot.Version) && !WriteMaps(Writer, Program)) ||
		    (Slot.Version == TextureSwitchVersion && !WriteTextureRoutes(Writer, Program)))
		{
			Error = TEXT("Cannot encode the material texture binding.");
			return false;
		}
		if (Slot.Version == AdditiveVersion)
		{
			FLinearColor Tint = Program.Nodes[0].Literal;
			Writer << Tint.R << Tint.G << Tint.B << Tint.A;
		}
	}
	if (Slot.Version == MultiInputVersion || GraphVersion != 0)
	{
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
	}
	else if (Slot.Version == ExpressionVersion)
	{
		int32 Vector = Program.VectorInput, Scalar = Program.ScalarInput;
		Writer << Vector << Scalar;
	}
	if (Program.Kind != EKind::UnlitTexture && Slot.Version != AdditiveVersion)
	{
		int32 Color = Program.Color, Count = Program.Nodes.Num();
		int32 Secondary = IsTintGraph(Slot.Version) ? Program.Opacity : Program.Roughness;
		Writer << Color << Secondary << Count;
		for (FNode Node : Program.Nodes)
		{
			if (!TransferNode(Writer, Node))
			{
				Error = TEXT("Failed to encode a portable surface operation.");
				return false;
			}
		}
	}
	if (Writer.IsError() || Writer.Tell() > MaxTextureSwitchBytes)
	{
		Error = TEXT("Failed to encode a portable surface.");
		return false;
	}
	Out = MoveTemp(Slot);
	return true;
}

bool Decode(const FResourceSlot& Slot, FProgram& Out, FString& Error)
{
	const bool bAdditiveGraph = IsTintGraph(Slot.Version);
	const bool bAllowSmallTable = IsExtendedVersion(Slot.Version) || bAdditiveGraph;
	const bool bMulti = Slot.Version == MultiInputVersion || bAllowSmallTable;
	const bool bExpression = Slot.Version == ExpressionVersion;
	const bool bAdditive = IsTintedVersion(Slot.Version);
	const bool bNamed = Slot.Version == NamedVersion || bExpression || Slot.Version == AdditiveVersion;
	const int32 Limit = Slot.Version == TextureSwitchVersion ? MaxTextureSwitchBytes
	                    : IsLibraryVersion(Slot.Version)     ? MaxLibraryBytes
	                    : bAdditiveGraph                     ? MaxAdditiveGraphBytes
	                    : bAdditive                          ? MaxAdditiveBytes
	                    : bMulti                             ? MaxMultiInputBytes
	                    : bExpression                        ? MaxExpressionBytes
	                    : bNamed                             ? MaxNamedBytes
	                                                         : MaxProgramBytes;
	if (!Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive) ||
	    (Slot.Version != Version && Slot.Version != UnlitVersion && !bNamed && !bMulti) ||
	    !Slot.Dependencies.IsEmpty() || Slot.Input.Num() < 17 || Slot.Input.Num() > Limit)
	{
		Error = TEXT("Invalid portable surface envelope.");
		return false;
	}
	FMemoryReader Reader(Slot.Input, true);
	uint8 Base = 0;
	int32 Size = 0, Count = 0;
	FProgram Program;
	Reader << Base;
	if (Slot.Version != Version)
	{
		uint8 Kind = 0;
		Reader << Kind;
		Program.Kind = static_cast<EKind>(Kind);
		bool bSupported;
		if (Slot.Version == ShadingPathVersion)
		{
			bSupported = UsesTint(Program.Kind);
		}
		else if (bAdditive)
		{
			bSupported =
			    Program.Kind == (Slot.Version == SolidSurfaceVersion ? EKind::SolidColor : EKind::AdditiveTexture);
		}
		else
		{
			bSupported = Program.Kind == EKind::UnlitColor || Program.Kind == EKind::UnlitTexture ||
			             ((bNamed || bMulti) && Program.Kind == EKind::Lit);
		}
		if (!bSupported)
		{
			Error = TEXT("Unknown surface kind for this protocol revision.");
			return false;
		}
	}
	Reader << Size;
	if (Reader.IsError() || Base || Size <= 0 || Size > MaxTemplateBytes || Size > Reader.TotalSize() - Reader.Tell())
	{
		Error = TEXT("Invalid portable surface template length.");
		return false;
	}
	Program.Template.SetNumUninitialized(Size);
	Reader.Serialize(Program.Template.GetData(), Size);
	if (bNamed &&
	    (!ReadSymbol(Reader, Program.ColorParameter) || !ReadSymbol(Reader, Program.RoughnessParameter) ||
	     !ReadSymbol(Reader, Program.TextureParameter) || (Slot.Version == NamedVersion && !HasCustomNames(Program))))
	{
		Error = TEXT("Invalid or redundant named surface bindings.");
		return false;
	}
	if (Program.Kind == EKind::UnlitTexture || Program.Kind == EKind::AdditiveTexture)
	{
		if ((bAdditiveGraph && !ReadSymbol(Reader, Program.TextureParameter)) ||
		    !ReadSymbol(Reader, Program.TexturePath, true) ||
		    (IsLibraryVersion(Slot.Version) && !ReadMaps(Reader, Program)) ||
		    (Slot.Version == TextureSwitchVersion && !ReadTextureRoutes(Reader, Program)))
		{
			Error = TEXT("Invalid portable surface texture binding.");
			return false;
		}
		if (Slot.Version == AdditiveVersion)
		{
			Program.Color = 0;
			FNode& Node = Program.Nodes.AddDefaulted_GetRef();
			Node.Op = EOperation::RGBA;
			FLinearColor& Tint = Node.Literal;
			Reader << Tint.R << Tint.G << Tint.B << Tint.A;
		}
	}
	if (bMulti)
	{
		int32 InputCount = 0;
		Reader << InputCount;
		if (Reader.IsError() || Program.Kind == EKind::UnlitTexture || InputCount < (bAllowSmallTable ? 0 : 1) ||
		    InputCount > MaxNumericInputs || InputCount * 9 + 12 > Reader.TotalSize() - Reader.Tell())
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
	}
	else if (bExpression)
	{
		Reader << Program.VectorInput << Program.ScalarInput;
		if (Reader.IsError() || !HasInputs(Program) || Program.Kind == EKind::UnlitTexture)
		{
			Error = TEXT("Missing or invalid numeric surface inputs.");
			return false;
		}
	}
	if (Program.Kind != EKind::UnlitTexture && Slot.Version != AdditiveVersion)
	{
		int32& Secondary = bAdditiveGraph ? Program.Opacity : Program.Roughness;
		Reader << Program.Color << Secondary << Count;
		// Even the smallest node has an opcode and one 32-bit operand.
		if (Reader.IsError() || Count <= 0 || Count > MaxNodes || Count * 5 > Reader.TotalSize() - Reader.Tell())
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
	}
	if (Reader.IsError() || Reader.Tell() != Reader.TotalSize())
	{
		Error = TEXT("Truncated or trailing data in surface expression stream.");
		return false;
	}
	if ((bAllowSmallTable ? Slot.Version : 0) != RequiredGraphVersion(Program))
	{
		Error = TEXT("Surface operations do not match the protocol revision.");
		return false;
	}
	if (!Validate(Program, bAllowSmallTable, Error))
	{
		return false;
	}
	Out = MoveTemp(Program);
	return true;
}

bool Evaluate(const FProgram& Program, const FTarget& Target, int32 QualityLevel, FValues& Out, FString& Error)
{
	const auto Permutation = Target.Permutation(QualityLevel);
	if (!Permutation.Feature || !ValidBindings(Program, RequiredGraphVersion(Program) != 0) || !ValidGraph(Program))
	{
		Error = TEXT("The requested surface permutation cannot be evaluated.");
		return false;
	}
	return Run(Program, Permutation, Out, Error);
}

bool Evaluate(const FProgram& Program, FStringView FeatureLevel, int32 QualityLevel, FValues& Out, FString& Error)
{
	if (Program.HasTextureSwitch() || RequiredGraphVersion(Program) == ShadingPathVersion)
	{
		Error = TEXT("Surface switches require the target renderer settings.");
		return false;
	}
	return Evaluate(Program, FTarget{FeatureLevel, false}, QualityLevel, Out, Error);
}
} // namespace ModContent::SurfaceIR
