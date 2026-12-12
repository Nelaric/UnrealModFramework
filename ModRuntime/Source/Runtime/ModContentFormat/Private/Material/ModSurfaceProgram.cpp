// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceProgram.cpp
 * @brief Checks and evaluates portable uniform surface expressions.
 */
#include "Material/ModSurfaceProgram.h"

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

// The path is a binding assertion. Only the export's validated object
// relocation can select a texture. Never intern or load this string.
bool ReadTexturePath(FMemoryReader& Reader, FString& Out)
{
	int32 Length = 0;
	Reader << Length;
	if (Reader.IsError() || Length <= 0 || Length > MaxPathBytes || Length != Reader.TotalSize() - Reader.Tell())
	{
		return false;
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
	if (!ValidTexturePath(Out))
	{
		return false;
	}
	const FTCHARToUTF8 Encoded(*Out);
	return Encoded.Length() == Length && FMemory::Memcmp(Bytes.GetData(), Encoded.Get(), Length) == 0;
}

// The only variable part of this UE 5.6 selector is the host revision.
// The renderer later authenticates that revision against its own asset.
// Constructing the fixed fields avoids reading untrusted string lengths
// and keeps Engine dependencies out of the portable format module.
bool ValidTemplate(const TArray<uint8>& Bytes, EKind Model)
{
	const bool bLit = Model == EKind::Lit;
	const bool bTexture = Model == EKind::UnlitTexture;
	if (!bLit && !bTexture && Model != EKind::UnlitColor)
	{
		return false;
	}
	TArray<uint8> Expected;
	FMemoryWriter Writer(Expected, true);
	FString Path = FString(bLit ? TemplatePath : bTexture ? TextureTemplatePath : ColorTemplatePath).ToLower();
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

	// Surface, opaque and single sided. The shading model and parameter
	// kinds are the UE 5.6 values in the canonical v2 binding protocol.
	uint8 Domain = 0, Blend = 0, TwoSided = 0;
	uint16 Shading = bLit ? 2 : 1;
	Writer << Revision << Domain << Blend << Shading << TwoSided;
	for (uint8 Kind = 0; Kind < 9; ++Kind)
	{
		int32 Count = bTexture ? (Kind == 3) : (Kind == 1 || (bLit && Kind == 0));
		Writer << Kind << Count;
		if (Count)
		{
			FString Name = bTexture ? TEXT("texture") : Kind == 0 ? TEXT("roughness") : TEXT("color");
			uint8 Global = 2;
			int32 Index = INDEX_NONE;
			Writer << Name << Global << Index;
		}
	}
	int32 Textures = bTexture ? 1 : 0, Collections = 0;
	Writer << Textures;
	if (bTexture)
	{
		FString DefaultTexture = TEXT("/engine/enginematerials/defaultdiffuse.defaultdiffuse");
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
	case EOperation::Add:
	case EOperation::Subtract:
	case EOperation::Multiply:
	case EOperation::Divide:
		return 2;
	case EOperation::Lerp:
		return 3;
	case EOperation::Feature:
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
	return !Ar.IsError();
}

bool ValidGraph(const FProgram& Program)
{
	const auto& Nodes = Program.Nodes;
	const bool bLit = Program.Kind == EKind::Lit;
	if ((!bLit && Program.Kind != EKind::UnlitColor) || !Program.TexturePath.IsEmpty() || Nodes.Num() > MaxNodes ||
	    !Nodes.IsValidIndex(Program.Color) ||
	    (bLit ? !Nodes.IsValidIndex(Program.Roughness) : Program.Roughness != INDEX_NONE))
	{
		return false;
	}
	TBitArray<> Used(false, Nodes.Num());
	Used[Program.Color] = true;
	if (bLit)
	{
		Used[Program.Roughness] = true;
	}
	for (int32 Index = Nodes.Num() - 1; Index >= 0; --Index)
	{
		const FNode& Node = Nodes[Index];
		const bool bSwitch = Node.Op == EOperation::Feature || Node.Op == EOperation::Quality;
		const int32 Count = Arity(Node.Op);
		if (Count < 0 || !Used[Index])
		{
			return false;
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
	return true;
}

struct FSample
{
	FLinearColor Value = FLinearColor::Black;
	int32 Width = 1;

	float Channel(int32 Index) const
	{
		return Value.Component(Width == 1 ? 0 : Index);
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

bool Arithmetic(EOperation Op, const FSample& A, const FSample& B, const FSample* Alpha, FSample& Out)
{
	Out.Width = FMath::Max(A.Width, B.Width);
	if ((A.Width != 1 && B.Width != 1 && A.Width != B.Width) ||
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
			// Do not rely on a shader backend's near-zero divisor rule.
			if (FMath::Abs(Y) < 1.e-4f)
			{
				return false;
			}
			Result = X / Y;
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
bool Run(const FProgram& Program, int32 Feature, int32 Quality, FValues& Out)
{
	TArray<FSample, TInlineAllocator<16>> Values;
	Values.Reserve(Program.Nodes.Num());
	for (const FNode& Node : Program.Nodes)
	{
		FSample Result;
		const auto& Inputs = Node.Inputs;
		if (Node.Op == EOperation::Feature || Node.Op == EOperation::Quality)
		{
			const int32 Choice = Inputs[Node.Op == EOperation::Feature ? Feature : Quality];
			Result = Values[Choice == INDEX_NONE ? Inputs[0] : Choice];
		}
		else if (Arity(Node.Op) == 0)
		{
			Result.Value = Node.Literal;
			Result.Width = Node.Op == EOperation::Scalar ? 1 : Node.Op == EOperation::RGB ? 3 : 4;
		}
		else if (!Arithmetic(Node.Op, Values[Inputs[0]], Values[Inputs[1]],
		                     Node.Op == EOperation::Lerp ? &Values[Inputs[2]] : nullptr, Result))
		{
			return false;
		}
		if (!Result.Valid())
		{
			return false;
		}
		Values.Add(Result);
	}
	const FSample& Color = Values[Program.Color];
	Out.Roughness = 0.5f;
	if (Program.Kind == EKind::Lit)
	{
		const FSample& Roughness = Values[Program.Roughness];
		if (Roughness.Width != 1)
		{
			return false;
		}
		Out.Roughness = Roughness.Value.R;
	}
	Out.Color =
	    FLinearColor(Color.Channel(0), Color.Channel(1), Color.Channel(2), Color.Width == 4 ? Color.Value.A : 1.0f);
	return true;
}

bool Validate(const FProgram& Program, FString& Error)
{
	if (!ValidTemplate(Program.Template, Program.Kind))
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
	// Inactive branches must also be valid on the receiving device.
	FValues Values;
	for (int32 Feature = 0; Feature <= 3; ++Feature)
	{
		for (int32 Quality = 0; Quality <= 4; ++Quality)
		{
			if (!Run(Program, Feature, Quality, Values))
			{
				Error = TEXT("Incompatible surface value widths or undefined arithmetic.");
				return false;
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
	Slot.Version = Program.Kind == EKind::Lit ? Version : UnlitVersion;
	FMemoryWriter Writer(Slot.Input, true);
	uint8 Base = 0;
	int32 Size = Program.Template.Num();
	Writer << Base;
	if (Slot.Version == UnlitVersion)
	{
		uint8 Kind = static_cast<uint8>(Program.Kind);
		Writer << Kind;
	}
	Writer << Size;
	Writer.Serialize(const_cast<uint8*>(Program.Template.GetData()), Size);
	if (Program.Kind == EKind::UnlitTexture)
	{
		const FTCHARToUTF8 Path(*Program.TexturePath);
		int32 Length = Path.Length();
		Writer << Length;
		Writer.Serialize(const_cast<void*>(static_cast<const void*>(Path.Get())), Length);
	}
	else
	{
		int32 Color = Program.Color, Roughness = Program.Roughness, Count = Program.Nodes.Num();
		Writer << Color << Roughness << Count;
		for (FNode Node : Program.Nodes)
		{
			if (!TransferNode(Writer, Node))
			{
				Error = TEXT("Failed to encode a portable surface operation.");
				return false;
			}
		}
	}
	if (Writer.IsError())
	{
		Error = TEXT("Failed to encode a portable surface.");
		return false;
	}
	Out = MoveTemp(Slot);
	return true;
}

bool Decode(const FResourceSlot& Slot, FProgram& Out, FString& Error)
{
	if (!Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive) ||
	    (Slot.Version != Version && Slot.Version != UnlitVersion) || !Slot.Dependencies.IsEmpty() ||
	    Slot.Input.Num() < 17 || Slot.Input.Num() > MaxProgramBytes)
	{
		Error = TEXT("Invalid portable surface envelope.");
		return false;
	}
	FMemoryReader Reader(Slot.Input, true);
	uint8 Base = 0;
	int32 Size = 0, Count = 0;
	FProgram Program;
	Reader << Base;
	if (Slot.Version == UnlitVersion)
	{
		uint8 Kind = 0;
		Reader << Kind;
		Program.Kind = static_cast<EKind>(Kind);
		if (Program.Kind != EKind::UnlitColor && Program.Kind != EKind::UnlitTexture)
		{
			Error = TEXT("Unknown unlit surface kind.");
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
	if (Program.Kind == EKind::UnlitTexture)
	{
		if (!ReadTexturePath(Reader, Program.TexturePath))
		{
			Error = TEXT("Invalid portable surface texture path.");
			return false;
		}
	}
	else
	{
		Reader << Program.Color << Program.Roughness << Count;
		if (Reader.IsError() || Count <= 0 || Count > MaxNodes)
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
	if (Reader.Tell() != Reader.TotalSize())
	{
		Error = TEXT("Unexpected data after surface expression stream.");
		return false;
	}
	if (!Validate(Program, Error))
	{
		return false;
	}
	Out = MoveTemp(Program);
	return true;
}

bool Evaluate(const FProgram& Program, FStringView FeatureLevel, int32 QualityLevel, FValues& Out, FString& Error)
{
	const int32 Feature = FeatureLevel == TEXT("ES3_1") ? 1
	                      : FeatureLevel == TEXT("SM5") ? 2
	                      : FeatureLevel == TEXT("SM6") ? 3
	                                                    : 0;
	if (!Feature || QualityLevel < 0 || QualityLevel > 4 || !ValidGraph(Program) ||
	    !Run(Program, Feature, (QualityLevel + 1) % 5, Out))
	{
		Error = TEXT("The requested surface permutation cannot be evaluated.");
		return false;
	}
	return true;
}
} // namespace ModContent::SurfaceIR
