// Copyright (c) 2026 Nelaric Contributors
/** @file ModPreshaderImage.cpp
 * @brief Links uniform expressions to the installed shader's float slots.
 * @details UE can emit a direct parameter evaluation or a bytecode
 * operation for the same material input. Keep the host destinations and
 * its other uniform computations intact in both representations.
 */
#include "ModPreshaderImage.h"

#include "ModMaterialShaderMap.h"
#include "ModSurfacePreshader.h"

#include "HAL/PlatformMemory.h"
#include "Serialization/MemoryImage.h"
#include "Shader/Preshader.h"

namespace ModContent::MaterialMaps
{
namespace PreshaderImage
{
using UE::Shader::EPreshaderOpcode;
using UE::Shader::EValueType;

constexpr int32 ArrayBytes = sizeof(FFrozenMemoryImagePtr) + 2 * sizeof(int32);
constexpr int32 MaxEntries = 65536;
constexpr int32 MaxCodeSize = 1024 * 1024;
static_assert(sizeof(TMemoryImageArray<uint8>) == ArrayBytes);
static_assert(sizeof(FMaterialUniformParameterEvaluation) == 4);
static_assert(sizeof(FMaterialUniformPreshaderHeader) == 16);
static_assert(sizeof(FMaterialUniformPreshaderField) == 12);
static_assert(sizeof(EValueType) == 1);

const FFieldLayoutDesc* FindField(const FTypeLayoutDesc& Type, const TCHAR* Name, uint32 Width)
{
	for (const FFieldLayoutDesc* Field = Type.Fields; Field; Field = Field->Next)
	{
		if (Field->Name && !FCString::Strcmp(Field->Name, Name))
		{
			return Field->Type && Field->Type->Size == Width && Width <= Type.Size && Field->Offset <= Type.Size - Width
			           ? Field
			           : nullptr;
		}
	}
	return nullptr;
}

// Read the copied image without ever dereferencing an address stored
// in it. Empty arrays have no allocation and can have a null pointer.
template <typename T>
bool ReadArray(const uint8* Image, int32 Size, int32 At, TArray<T>& Out, int32 ExpectedStart = INDEX_NONE)
{
	if (At < 0 || At > Size - ArrayBytes)
	{
		return false;
	}
	const uint8* Header = Image + At;
	const int32 Count = FPlatformMemory::ReadUnaligned<int32>(Header + 8);
	const int32 Capacity = FPlatformMemory::ReadUnaligned<int32>(Header + 12);
	if (Count < 0 || Count != Capacity || Count > (sizeof(T) == 1 ? MaxCodeSize : MaxEntries))
	{
		return false;
	}
	FFrozenMemoryImagePtr Pointer{};
	FMemory::Memcpy(&Pointer, Header, sizeof(Pointer));
	if (!Count)
	{
		return !Pointer.Packed || (Pointer.IsFrozen() && Pointer.GetTypeIndex() == INDEX_NONE);
	}
	const int64 Address = int64(At) + Pointer.GetOffsetFromThis();
	const int32 Bytes = Count * int32(sizeof(T));
	if (!Pointer.IsFrozen() || Pointer.GetTypeIndex() != INDEX_NONE || Address < 0 || Address > Size - Bytes ||
	    (ExpectedStart != INDEX_NONE && Address != ExpectedStart))
	{
		return false;
	}
	Out.SetNumUninitialized(Count);
	FMemory::Memcpy(Out.GetData(), Image + Address, Bytes);
	return true;
}

template <typename T> void WriteArray(uint8* Image, int32& Start, int32 At, const TArray<T>& Values)
{
	FFrozenMemoryImagePtr Pointer{};
	Pointer.SetIsFrozen(true);
	Pointer.SetTypeIndex(INDEX_NONE);
	Pointer.SetOffsetFromThis(int64(Start) - At);
	const int32 Count = Values.Num();
	const int32 Bytes = Count * int32(sizeof(T));
	FMemory::Memcpy(Image + At, &Pointer, sizeof(Pointer));
	FMemory::Memcpy(Image + At + 8, &Count, sizeof(Count));
	FMemory::Memcpy(Image + At + 12, &Count, sizeof(Count));
	FMemory::Memcpy(Image + Start, Values.GetData(), Bytes);
	Start += Bytes;
}

// The numeric table is relocated as a whole. Preshaders and the
// template's direct evaluations still need the original indices.
bool PrepareNumericInputs(const SurfaceIR::FProgram& Surface, const FSurfaceLayout& Layout, const uint8* Image,
                          FPreshaderImage& Out)
{
	const FPreshaderLayout& Host = Layout.Preshaders;
	if (Surface.NumericInputs.IsEmpty() || Surface.NumericInputs.Num() > SurfaceIR::MaxNumericInputs ||
	    Host.Parameters > MaxEntries - Surface.NumericInputs.Num() || Host.NumericHeader < 0 || Host.NumericStart < 0 ||
	    Host.NameField < 0 || Host.InputNames.Num() != Host.Parameters ||
	    !ReadArray(Image, Layout.ImageSize, Host.NumericHeader, Out.Numeric, Host.NumericStart) ||
	    Out.Numeric.Num() != Host.Parameters)
	{
		return false;
	}

	// Keep the host's original defaults and write new values in their
	// own storage, even when an authored name matches a template name.
	Out.Numeric.Reserve(Host.Parameters + Surface.NumericInputs.Num());
	for (const auto& Input : Surface.NumericInputs)
	{
		if (!Surface.Nodes.IsValidIndex(Input.Node))
		{
			return false;
		}
		const SurfaceIR::FNode& Leaf = Surface.Nodes[Input.Node];
		const bool bVector = Leaf.Op == SurfaceIR::EOperation::RGBA;
		if (!bVector && Leaf.Op != SurfaceIR::EOperation::Scalar)
		{
			return false;
		}
		const int32 WidthBytes = bVector ? sizeof(FLinearColor) : sizeof(float);
		const int64 Start = Align(int64(Layout.DefaultsSize) + Out.Defaults.Num(), WidthBytes);
		if (Start > MaxSectionSize - WidthBytes)
		{
			return false;
		}
		Out.Defaults.SetNumZeroed(int32(Start) + WidthBytes - Layout.DefaultsSize);
		FMemory::Memcpy(Out.Defaults.GetData() + (int32(Start) - Layout.DefaultsSize), &Leaf.Literal, WidthBytes);

		// The loader supplies the name from the script patch stream.
		FMaterialNumericParameterInfo& Entry = Out.Numeric.AddZeroed_GetRef();
		Entry.ParameterInfo.Index = INDEX_NONE;
		Entry.ParameterInfo.Association = EMaterialParameterAssociation::GlobalParameter;
		Entry.ParameterType = bVector ? EMaterialParameterType::Vector : EMaterialParameterType::Scalar;
		Entry.DefaultValueOffset = uint32(Start);
	}
	return true;
}

int32 Width(EValueType Type)
{
	return Type >= EValueType::Float1 && Type <= EValueType::Float4 ? int32(Type) - int32(EValueType::Float1) + 1 : 0;
}

// The installed templates use numeric opcodes only. Parse operands by
// opcode so a parameter byte inside a literal can never be mistaken for
// a reference. Instructions with relative jumps cannot be copied this way.
int32 OperandSize(EPreshaderOpcode Op, TConstArrayView<uint8> Remaining)
{
	switch (Op)
	{
	case EPreshaderOpcode::ConstantZero:
	case EPreshaderOpcode::Constant:
	{
		const int32 Lanes = Remaining.IsEmpty() ? 0 : Width(EValueType(Remaining[0]));
		return Lanes ? 1 + (Op == EPreshaderOpcode::Constant ? 4 * Lanes : 0) : INDEX_NONE;
	}
	case EPreshaderOpcode::Parameter:
	case EPreshaderOpcode::PushValue:
		return 2;
	case EPreshaderOpcode::ComponentSwizzle:
		return 5;
	case EPreshaderOpcode::Add:
	case EPreshaderOpcode::Sub:
	case EPreshaderOpcode::Mul:
	case EPreshaderOpcode::Div:
	case EPreshaderOpcode::Min:
	case EPreshaderOpcode::Max:
	case EPreshaderOpcode::Clamp:
	case EPreshaderOpcode::Saturate:
	case EPreshaderOpcode::Neg:
	case EPreshaderOpcode::AppendVector:
	case EPreshaderOpcode::Assign:
		return 0;
	default:
		return INDEX_NONE;
	}
}

/// The new instructions are produced locally from validated surface IR.
struct FOperations
{
	const FPreshaderLayout& Host;
	EValueType ColorType;
	TArray<uint8> Color;
	TArray<uint8> Roughness;
	TArray<uint8> Atlas;
	TArray<uint8> Transforms[SurfaceIR::TransformCount];
	uint32 TransformUsed = 0;
	bool bColorUsed = false;
	bool bRoughnessUsed = false;
	bool bAtlasUsed = false;

	const TArray<uint8>* Binding(int32 Index)
	{
		if (Index == Host.Vector)
		{
			bColorUsed = true;
			return &Color;
		}
		if (Index == Host.AtlasVector)
		{
			bAtlasUsed = true;
			return &Atlas;
		}
		for (int32 Role = 0; Role < SurfaceIR::TransformCount; ++Role)
		{
			if (Index == Host.TransformVectors[Role] && !Transforms[Role].IsEmpty())
			{
				TransformUsed |= 1u << Role;
				return &Transforms[Role];
			}
		}
		if (Index == Host.Scalar)
		{
			bRoughnessUsed = true;
			return &Roughness;
		}
		return nullptr;
	}

	// Preserve the original stack signature even when a template
	// swizzles the result or mixes in the editor selection color.
	bool Substitute(TConstArrayView<uint8> Source, TArray<uint8>& Out)
	{
		while (!Source.IsEmpty())
		{
			const EPreshaderOpcode Op = EPreshaderOpcode(Source[0]);
			const int32 WidthBytes = OperandSize(Op, Source.RightChop(1));
			if (WidthBytes < 0 || WidthBytes >= Source.Num() || Out.Num() > MaxCodeSize - 1 - WidthBytes)
			{
				return false;
			}
			const TArray<uint8>* Replacement = nullptr;
			if (Op == EPreshaderOpcode::Parameter)
			{
				const uint16 Index = FPlatformMemory::ReadUnaligned<uint16>(Source.GetData() + 1);
				if (Index >= Host.Parameters)
				{
					return false;
				}
				Replacement = Binding(Index);
			}
			if (Replacement)
			{
				// A parameter pushes RGBA even when a later swizzle only
				// uses alpha. Additive programs already supply all four lanes.
				constexpr uint8 AppendAlpha[] = {uint8(EPreshaderOpcode::ComponentSwizzle), 1, 3, 0, 0, 0,
				                                 uint8(EPreshaderOpcode::AppendVector)};
				const bool bRestoreAlpha = Replacement == &Color && ColorType == EValueType::Float3;
				const int32 Extra = bRestoreAlpha ? 1 + WidthBytes + int32(sizeof(AppendAlpha)) : 0;
				if (Replacement->Num() > MaxCodeSize - Out.Num() - Extra)
				{
					return false;
				}
				Out.Append(*Replacement);
				if (bRestoreAlpha)
				{
					Out.Append(Source.GetData(), 1 + WidthBytes);
					Out.Append(AppendAlpha, UE_ARRAY_COUNT(AppendAlpha));
				}
			}
			else
			{
				Out.Append(Source.GetData(), 1 + WidthBytes);
			}
			Source = Source.RightChop(1 + WidthBytes);
		}
		return true;
	}
};
} // namespace PreshaderImage

void FPreshaderLayout::Capture(const FUniformExpressionSet& Expressions,
                               TConstArrayView<FMaterialNumericParameterInfo> Numeric, const uint8* Image,
                               const FSurfaceLayout& Layout)
{
	using namespace PreshaderImage;
	const auto* Type = FTypeLayoutDesc::Find(FHashedName(TEXT("FUniformExpressionSet")).GetHash());
	const UPTRINT Base = reinterpret_cast<UPTRINT>(Image);
	const UPTRINT Object = reinterpret_cast<UPTRINT>(&Expressions);
	if (!Type || Type->Size != sizeof(Expressions) || Object < Base || Object - Base > uint32(Layout.ImageSize) ||
	    Type->Size > uint32(Layout.ImageSize) - (Object - Base) || Numeric.Num() > MaxEntries)
	{
		return;
	}
	const auto* Evaluations = FindField(*Type, TEXT("UniformParameterEvaluations"), ArrayBytes);
	const auto* Programs = FindField(*Type, TEXT("UniformPreshaders"), ArrayBytes);
	const auto* Outputs = FindField(*Type, TEXT("UniformPreshaderFields"), ArrayBytes);
	const auto* Count = FindField(*Type, TEXT("UniformPreshaderBufferSize"), sizeof(uint32));
	const auto* Stream = FindField(*Type, TEXT("UniformPreshaderData"), sizeof(UE::Shader::FPreshaderData));
	const auto* Data = Stream ? FindField(*Stream->Type, TEXT("Data"), ArrayBytes) : nullptr;
	if (!Evaluations || !Programs || !Outputs || !Count || !Data)
	{
		return;
	}
	const int32 Start = int32(Object - Base);
	FPreshaderLayout Target;
	Target.Direct = Start + Evaluations->Offset;
	Target.Headers = Start + Programs->Offset;
	Target.Fields = Start + Outputs->Offset;
	Target.Code = Start + Stream->Offset + Data->Offset;
	Target.Registers = FPlatformMemory::ReadUnaligned<uint32>(Image + Start + Count->Offset);
	Target.Parameters = Numeric.Num();
	const auto* Inputs = FindField(*Type, TEXT("UniformNumericParameters"), ArrayBytes);
	const UPTRINT Table = reinterpret_cast<UPTRINT>(Numeric.GetData());
	const int64 TableBytes = int64(Numeric.Num()) * sizeof(FMaterialNumericParameterInfo);
	if (Inputs && !Numeric.IsEmpty() && Table >= Base && TableBytes <= Layout.ImageSize &&
	    Table - Base <= UPTRINT(Layout.ImageSize - TableBytes))
	{
		Target.NumericHeader = Start + Inputs->Offset;
		Target.NumericStart = int32(Table - Base);
		Target.NameField = int32(reinterpret_cast<UPTRINT>(&Numeric[0].ParameterInfo.Name) - Table);
		Target.InputNames.SetNum(Numeric.Num());
	}
	for (int32 Index = 0; Index < Numeric.Num(); ++Index)
	{
		const UPTRINT Address = reinterpret_cast<UPTRINT>(&Numeric[Index].DefaultValueOffset);
		if (Address == Base + Layout.ColorIndex)
		{
			Target.Vector = Index;
		}
		else if (Layout.RoughnessIndex != INDEX_NONE && Address == Base + Layout.RoughnessIndex)
		{
			Target.Scalar = Index;
		}
		else if (Numeric[Index].ParameterInfo == FHashedMaterialParameterInfo(SurfaceIR::AtlasCoordinates))
		{
			if (Target.AtlasVector != INDEX_NONE || Numeric[Index].ParameterType != EMaterialParameterType::Vector)
			{
				return;
			}
			Target.AtlasVector = Index;
		}
		else
		{
			static_assert(UE_ARRAY_COUNT(SurfaceIR::TransformParameters) == SurfaceIR::TransformCount);
			for (int32 Role = 0; Role < SurfaceIR::TransformCount; ++Role)
			{
				if (Numeric[Index].ParameterInfo == FHashedMaterialParameterInfo(SurfaceIR::TransformParameters[Role]))
				{
					const uint32 At = Numeric[Index].DefaultValueOffset;
					const FLinearColor Identity = SurfaceIR::DefaultTransform(Role);
					if (Target.TransformVectors[Role] != INDEX_NONE ||
					    Numeric[Index].ParameterType != EMaterialParameterType::Vector ||
					    int64(At) + sizeof(Identity) > uint32(Layout.DefaultsSize) ||
					    FMemory::Memcmp(Image + Layout.DefaultsStart + At, &Identity, sizeof(Identity)))
					{
						return;
					}
					Target.TransformVectors[Role] = Index;
				}
			}
		}
	}
	if (Target.Registers && Target.Registers <= 4096 && Target.Vector >= 0 &&
	    (Layout.Kind != SurfaceIR::EKind::Lit || Target.Scalar >= 0))
	{
		*this = Target;
	}
}

bool FPreshaderLayout::Overlaps(int32 Offset, int32 Size) const
{
	for (const int32 At : {Direct, Headers, Fields, Code})
	{
		if (At >= 0 && Offset < At + PreshaderImage::ArrayBytes && Offset + Size > At)
		{
			return true;
		}
	}
	return false;
}

bool FPreshaderImage::Prepare(const SurfaceIR::FProgram& Surface, const SurfaceIR::FTarget& Target, int32 Quality,
                              const FSurfaceLayout& Layout, const uint8* Image, FString& Error)
{
	using namespace PreshaderImage;
	const FPreshaderLayout& Host = Layout.Preshaders;
	TArray<FMaterialUniformParameterEvaluation> Direct;
	TArray<uint8> Original;
	if (Host.Vector < 0 || !ReadArray(Image, Layout.ImageSize, Host.Direct, Direct) ||
	    !ReadArray(Image, Layout.ImageSize, Host.Headers, Headers) ||
	    !ReadArray(Image, Layout.ImageSize, Host.Fields, Fields) ||
	    !ReadArray(Image, Layout.ImageSize, Host.Code, Original))
	{
		Error = TEXT("The installed surface has no compatible uniform program tables.");
		return false;
	}

	if (!Surface.NumericInputs.IsEmpty() && !PrepareNumericInputs(Surface, Layout, Image, *this))
	{
		Error = TEXT("The installed material has no compatible numeric parameter table.");
		return false;
	}

	const bool bAdditive = SurfaceIR::UsesTint(Layout.Kind);
	FOperations Ops{Host, bAdditive ? EValueType::Float4 : EValueType::Float3, {}, {}, {}, {}};
	if (!CompileSurfacePreshaders(Surface, Target, Quality, Host.Parameters, Ops.Color, Ops.Roughness, Ops.Atlas,
	                              Ops.Transforms, Error))
	{
		return false;
	}
	const bool bLit = Layout.Kind == SurfaceIR::EKind::Lit;
	const bool bAtlas = Surface.SelectTexture(0, Target.Permutation(Quality)).Atlas.IsSet();
	if (Ops.Color.IsEmpty() || bLit == Ops.Roughness.IsEmpty() || bAtlas == Ops.Atlas.IsEmpty() ||
	    bAtlas != (Host.AtlasVector != INDEX_NONE))
	{
		Error = TEXT("Missing compiled material expression output.");
		return false;
	}

	// These are float offsets, not byte offsets. UE reports the total
	// buffer capacity in units of float4 registers.
	const uint32 Capacity = Host.Registers * 4;
	TBitArray<> Occupied(false, Capacity);
	auto Claim = [&](uint32 At, uint32 Count)
	{
		if (!Count || Count > Capacity || At > Capacity - Count)
		{
			return false;
		}
		for (uint32 I = At; I < At + Count; ++I)
		{
			if (Occupied[I])
			{
				return false;
			}
			Occupied[I] = true;
		}
		return true;
	};

	for (FMaterialUniformPreshaderHeader& Header : Headers)
	{
		if (Header.NumFields != 1 || Header.FieldIndex >= uint32(Fields.Num()) || Header.OpcodeSize == 0 ||
		    Header.OpcodeOffset >= uint32(Original.Num()) ||
		    Header.OpcodeSize > uint32(Original.Num()) - Header.OpcodeOffset)
		{
			Error = TEXT("Invalid installed material preshader range.");
			return false;
		}
		const FMaterialUniformPreshaderField& Field = Fields[Header.FieldIndex];
		const auto Instructions = MakeArrayView(Original).Slice(Header.OpcodeOffset, Header.OpcodeSize);
		Header.OpcodeOffset = Code.Num();
		if (Field.ComponentIndex || !Claim(Field.BufferOffset, Width(Field.Type)) ||
		    !Ops.Substitute(Instructions, Code))
		{
			Error = TEXT("Unsupported installed material preshader instruction or output.");
			return false;
		}
		Header.OpcodeSize = Code.Num() - Header.OpcodeOffset;
	}

	// UE runs direct evaluations first. Append a preshader for each
	// direct surface output to populate that same location afterwards.
	for (const FMaterialUniformParameterEvaluation& Evaluation : Direct)
	{
		if (Evaluation.ParameterIndex >= Host.Parameters)
		{
			Error = TEXT("Invalid direct material parameter index.");
			return false;
		}
		const TArray<uint8>* Replacement = Ops.Binding(Evaluation.ParameterIndex);
		if (!Replacement)
		{
			continue;
		}
		const bool bVector = Evaluation.ParameterIndex != Host.Scalar;
		if (!Claim(Evaluation.BufferOffset, bVector ? 4 : 1) || Replacement->Num() > MaxCodeSize - Code.Num())
		{
			Error = TEXT("The direct material parameter does not fit the installed buffer.");
			return false;
		}
		auto& Header = Headers.AddZeroed_GetRef();
		Header.FieldIndex = Fields.Num();
		Header.NumFields = 1;
		Header.OpcodeOffset = Code.Num();
		Header.OpcodeSize = Replacement->Num();
		auto& Field = Fields.AddZeroed_GetRef();
		Field.BufferOffset = Evaluation.BufferOffset;
		Field.Type = bVector ? Ops.ColorType : EValueType::Float1;
		Code.Append(*Replacement);
	}
	for (int32 Role = 0; Role < SurfaceIR::TransformCount; ++Role)
	{
		if (bool(Ops.TransformUsed & (1u << Role)) != !Ops.Transforms[Role].IsEmpty())
		{
			Error = TEXT("The installed shader has no matching texture coordinate or vertex transform input.");
			return false;
		}
	}
	if (!Ops.bColorUsed || Ops.bRoughnessUsed != bLit || Ops.bAtlasUsed != bAtlas)
	{
		Error = TEXT("The installed shader does not evaluate the required surface parameters.");
		return false;
	}
	return true;
}

int64 FPreshaderImage::Growth(int64 Start) const
{
	if (Code.IsEmpty())
	{
		return 0;
	}
	return Align(Start, 16) - Start + int64(Numeric.Num()) * sizeof(FMaterialNumericParameterInfo) +
	       int64(Headers.Num()) * sizeof(FMaterialUniformPreshaderHeader) +
	       int64(Fields.Num()) * sizeof(FMaterialUniformPreshaderField) + Code.Num();
}

void FPreshaderImage::Write(uint8* Image, int32 Start, const FPreshaderLayout& Layout) const
{
	if (!Code.IsEmpty())
	{
		int32 Cursor = Align(Start, 16);
		if (!Numeric.IsEmpty())
		{
			PreshaderImage::WriteArray(Image, Cursor, Layout.NumericHeader, Numeric);
		}
		PreshaderImage::WriteArray(Image, Cursor, Layout.Headers, Headers);
		PreshaderImage::WriteArray(Image, Cursor, Layout.Fields, Fields);
		PreshaderImage::WriteArray(Image, Cursor, Layout.Code, Code);
	}
}
} // namespace ModContent::MaterialMaps
