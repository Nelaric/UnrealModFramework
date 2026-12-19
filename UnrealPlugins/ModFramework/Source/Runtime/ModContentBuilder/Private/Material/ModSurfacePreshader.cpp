// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfacePreshader.cpp
 * @brief Lowers numeric surface expressions to UE 5.6 preshader opcodes.
 * @details Feature and quality switches are resolved on the target.
 * Parameter reads remain live for subsequent material instance overrides.
 */
#include "ModSurfacePreshader.h"

#include "Algo/BinarySearch.h"
#include "Shader/Preshader.h"

namespace ModContent::MaterialMaps
{
namespace SurfacePreshader
{
using SurfaceIR::EOperation;
using SurfaceIR::FNode;
using EOpcode = UE::Shader::EPreshaderOpcode;
using UE::Shader::EValueType;

static_assert(sizeof(float) == 4 && sizeof(EValueType) == 1 && sizeof(EOpcode) == 1);

// A compact DAG can expand to an enormous tree. Charge every step,
// including switches and repeated operands, before following its edges.
// One step emits at most a float4 constant (18 bytes).
constexpr int32 MaxSteps = SurfaceIR::MaxExpressionSteps;
constexpr int32 MaxStack = 2 * SurfaceIR::MaxNodes + 1;
constexpr uint8 RgbMask = 0x7;

/// A pending node or an arithmetic instruction following its operands.
struct FStep
{
	// Unary instructions retain their node for the channel mask.
	// Binary instructions, including lerp expansions, use INDEX_NONE.
	int32 Node;
	EOpcode Opcode = EOpcode::Nop;
	bool bRawVector = false;
};

/// Static stack entry tracking scalar expansion and parameter dependence.
struct FOperand
{
	int32 Width;
	bool bDynamic;
};

class FCompiler
{
public:
	FCompiler(const SurfaceIR::FProgram& InSurface, int32 InFeature, int32 InQuality, int32 InVector, int32 InScalar,
	          int32 InFirstInput)
	    : Surface(InSurface), Feature(InFeature), Quality(InQuality), VectorIndex(InVector), ScalarIndex(InScalar),
	      FirstInput(InFirstInput)
	{
	}

	bool Compile(int32 Root, bool bColor, TArray<uint8>& Out)
	{
		Stack.Reset();
		int32 Remaining = MaxSteps;
		if (!EmitRoot(Root, Remaining) || (bColor ? Stack.Last().Width == 2 : Stack.Last().Width != 1))
		{
			return false;
		}
		if (bColor && Stack.Last().Width != 3)
		{
			Stack.Last().Width = WriteSwizzle(RgbMask, Stack.Last().Width == 1);
		}
		if (bColor && Surface.Kind == SurfaceIR::EKind::AdditiveTexture)
		{
			// The template reads RGB and alpha from one vector. Keep RGB on
			// the stack and reserve one step to append the opacity result.
			--Remaining;
			if (!EmitRoot(Surface.Opacity, Remaining) || Stack.Last().Width != 1 || !Binary(EOpcode::AppendVector))
			{
				return false;
			}
		}
		Out = MoveTemp(Code);
		return true;
	}

private:
	bool EmitRoot(int32 Root, int32& Remaining)
	{
		const int32 Depth = Stack.Num();
		Pending.Add({Root});
		while (!Pending.IsEmpty())
		{
			if (--Remaining < 0 || Stack.Num() > MaxStack || Pending.Num() > 6 * SurfaceIR::MaxNodes)
			{
				return false;
			}
			const FStep Step = Pending.Pop(EAllowShrinking::No);
			if (!Emit(Step))
			{
				return false;
			}
		}
		return Stack.Num() == Depth + 1;
	}

	int32 WriteSwizzle(uint8 Mask, bool bBroadcast = false)
	{
		// UE always consumes four indices, even for a scalar result.
		uint8 Indices[4]{};
		uint8 Count = 0;
		for (uint8 Lane = 0; Lane < 4; ++Lane)
		{
			if (Mask & (1u << Lane))
			{
				Indices[Count++] = bBroadcast ? 0 : Lane;
			}
		}
		Code.Add(uint8(EOpcode::ComponentSwizzle));
		Code.Add(Count);
		Code.Append(Indices, UE_ARRAY_COUNT(Indices));
		return Count;
	}

	bool Emit(const FStep& Step)
	{
		if (Step.Opcode == EOpcode::Nop)
		{
			return Expand(Step.Node, Step.bRawVector);
		}
		if (Step.Node == INDEX_NONE)
		{
			return Binary(Step.Opcode);
		}
		if (Stack.IsEmpty())
		{
			return false;
		}
		FOperand& Input = Stack.Last();
		switch (Step.Opcode)
		{
		case EOpcode::ComponentSwizzle:
		{
			const uint8 Mask = Surface.Nodes[Step.Node].Channels;
			if (!Mask || Mask >= (1u << Input.Width))
			{
				return false;
			}
			Input.Width = WriteSwizzle(Mask);
			return true;
		}
		case EOpcode::Length:
			// UE lowers scalar length and distance directly to Abs,
			// avoiding precision loss from squaring before taking a root.
			Code.Add(uint8(Input.Width == 1 ? EOpcode::Abs : EOpcode::Length));
			Input.Width = 1;
			return true;
		case EOpcode::Sin:
		case EOpcode::Cos:
		case EOpcode::Atan:
			if (Input.Width != 1)
			{
				return false;
			}
			break;
		default:
			// Other unary operations preserve the input width.
			break;
		}
		Code.Add(uint8(Step.Opcode));
		return true;
	}

	bool ReadParameter(int32 Index, int32 Width)
	{
		if (Index < 0 || Index > MAX_uint16)
		{
			return false;
		}
		Code.Add(uint8(EOpcode::Parameter));
		Code.Add(uint8(Index));
		Code.Add(uint8(Index >> 8));
		if (Width == 3)
		{
			WriteSwizzle(RgbMask);
		}
		Stack.Add({Width, true});
		return true;
	}

	bool Literal(const FNode& Node)
	{
		const int32 Width = Node.Op == EOperation::Scalar ? 1 : Node.Op == EOperation::RGB ? 3 : 4;
		const EValueType Type = Width == 1 ? EValueType::Float1 : Width == 3 ? EValueType::Float3 : EValueType::Float4;
		Code.Add(uint8(EOpcode::Constant));
		Code.Add(uint8(Type));
		for (int32 Component = 0; Component < Width; ++Component)
		{
			const float Value = Node.Literal.Component(Component);
			if (!FMath::IsFinite(Value))
			{
				return false;
			}
			Code.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
		}
		Stack.Add({Width, false});
		return true;
	}

	bool Binary(EOpcode Op)
	{
		if (Stack.Num() < 2)
		{
			return false;
		}
		const FOperand B = Stack.Pop(EAllowShrinking::No);
		FOperand& A = Stack.Last();
		if (Op == EOpcode::AppendVector)
		{
			if (A.Width + B.Width > 4)
			{
				return false;
			}
			A.Width += B.Width;
		}
		else if (Op == EOpcode::Dot)
		{
			if (A.Width != B.Width)
			{
				return false;
			}
			A.Width = 1;
		}
		else if (Op == EOpcode::Cross)
		{
			if (A.Width != 3 || B.Width != 3)
			{
				return false;
			}
		}
		else if (Op == EOpcode::Fmod)
		{
			// UE gives Fmod the width of its dividend.
			if (B.bDynamic || (B.Width != 1 && B.Width != A.Width))
			{
				return false;
			}
		}
		else
		{
			// A validated constant divisor is safe across instance changes.
			if ((Op == EOpcode::Div && B.bDynamic) || (A.Width != B.Width && A.Width != 1 && B.Width != 1))
			{
				return false;
			}
			A.Width = FMath::Max(A.Width, B.Width);
		}
		A.bDynamic = A.bDynamic || B.bDynamic;
		Code.Add(uint8(Op));
		return true;
	}

	bool QueueUnary(int32 Index, EOpcode Op)
	{
		Pending.Add({Index, Op});
		// Only a direct channel selection can read a parameter's alpha.
		// Switches and other expressions retain their logical widths.
		Pending.Add({Surface.Nodes[Index].Inputs[0], EOpcode::Nop, Op == EOpcode::ComponentSwizzle});
		return true;
	}

	bool Expand(int32 Index, bool bRawVector)
	{
		if (!Surface.Nodes.IsValidIndex(Index))
		{
			return false;
		}
		const FNode& Node = Surface.Nodes[Index];
		const int32 VectorWidth = bRawVector ? 4 : 3;
		// The portable table is in node order. Its position, independent
		// of the material cache's set order, selects the appended entry.
		if (!Surface.NumericInputs.IsEmpty())
		{
			const int32 Position = Algo::LowerBoundBy(Surface.NumericInputs, Index, &SurfaceIR::FNumericInput::Node);
			if (Surface.NumericInputs.IsValidIndex(Position) && Surface.NumericInputs[Position].Node == Index)
			{
				return (Node.Op == EOperation::Scalar || Node.Op == EOperation::RGBA) &&
				       ReadParameter(FirstInput + Position, Node.Op == EOperation::RGBA ? VectorWidth : 1);
			}
		}
		if (Index == Surface.VectorInput)
		{
			return Node.Op == EOperation::RGBA && ReadParameter(VectorIndex, VectorWidth);
		}
		if (Index == Surface.ScalarInput)
		{
			return Node.Op == EOperation::Scalar && ReadParameter(ScalarIndex, 1);
		}

		const auto& Inputs = Node.Inputs;
		EOpcode Op;
		switch (Node.Op)
		{
		case EOperation::Scalar:
		case EOperation::RGB:
		case EOperation::RGBA:
			return Literal(Node);
		case EOperation::Feature:
		case EOperation::Quality:
		{
			const int32 Pin = Inputs[Node.Op == EOperation::Feature ? Feature : Quality];
			Pending.Add({Pin == INDEX_NONE ? Inputs[0] : Pin});
			return true;
		}
		case EOperation::Add:
			Op = EOpcode::Add;
			break;
		case EOperation::Subtract:
			Op = EOpcode::Sub;
			break;
		case EOperation::Multiply:
			Op = EOpcode::Mul;
			break;
		case EOperation::Divide:
			Op = EOpcode::Div;
			break;
		case EOperation::Append:
			Op = EOpcode::AppendVector;
			break;
		case EOperation::Min:
			Op = EOpcode::Min;
			break;
		case EOperation::Max:
			Op = EOpcode::Max;
			break;
		case EOperation::Dot:
			Op = EOpcode::Dot;
			break;
		case EOperation::Cross:
			Op = EOpcode::Cross;
			break;
		case EOperation::Fmod:
			Op = EOpcode::Fmod;
			break;
		case EOperation::Channels:
			return QueueUnary(Index, EOpcode::ComponentSwizzle);
		case EOperation::Abs:
			return QueueUnary(Index, EOpcode::Abs);
		case EOperation::Saturate:
			return QueueUnary(Index, EOpcode::Saturate);
		case EOperation::Floor:
			return QueueUnary(Index, EOpcode::Floor);
		case EOperation::Ceil:
			return QueueUnary(Index, EOpcode::Ceil);
		case EOperation::Frac:
			return QueueUnary(Index, EOpcode::Frac);
		case EOperation::Sign:
			return QueueUnary(Index, EOpcode::Sign);
		case EOperation::Trunc:
			return QueueUnary(Index, EOpcode::Trunc);
		case EOperation::Length:
			return QueueUnary(Index, EOpcode::Length);
		case EOperation::Normalize:
			return QueueUnary(Index, EOpcode::Normalize);
		case EOperation::Round:
			return QueueUnary(Index, EOpcode::Round);
		case EOperation::Sin:
			return QueueUnary(Index, EOpcode::Sin);
		case EOperation::Cos:
			return QueueUnary(Index, EOpcode::Cos);
		case EOperation::Atan:
			return QueueUnary(Index, EOpcode::Atan);
		case EOperation::Sqrt:
			return QueueUnary(Index, EOpcode::Sqrt);
		case EOperation::Lerp:
			// Schedule A + (B - A) * Alpha in reverse execution order.
			Pending.Add({INDEX_NONE, EOpcode::Add});
			Pending.Add({INDEX_NONE, EOpcode::Mul});
			Pending.Add({Inputs[2]});
			Pending.Add({INDEX_NONE, EOpcode::Sub});
			Pending.Add({Inputs[0]});
			Pending.Add({Inputs[1]});
			Pending.Add({Inputs[0]});
			return true;
		default:
			return false;
		}
		Pending.Add({INDEX_NONE, Op});
		Pending.Add({Inputs[1]});
		Pending.Add({Inputs[0]});
		return true;
	}

	const SurfaceIR::FProgram& Surface;
	const int32 Feature;
	const int32 Quality;
	const int32 VectorIndex;
	const int32 ScalarIndex;
	const int32 FirstInput;
	TArray<FStep, TInlineAllocator<32>> Pending;
	TArray<FOperand, TInlineAllocator<16>> Stack;
	TArray<uint8> Code;
};
} // namespace SurfacePreshader

bool CompileSurfacePreshaders(const SurfaceIR::FProgram& Surface, FStringView FeatureLevel, int32 QualityLevel,
                              int32 VectorParameterIndex, int32 ScalarParameterIndex, int32 FirstInputIndex,
                              TArray<uint8>& ColorCode, TArray<uint8>& RoughnessCode, FString& Error)
{
	const bool bLit = Surface.Kind == SurfaceIR::EKind::Lit;
	const bool bAdditive = Surface.Kind == SurfaceIR::EKind::AdditiveTexture && Surface.Opacity != INDEX_NONE;
	const bool bVector = Surface.VectorInput != INDEX_NONE;
	const bool bScalar = Surface.ScalarInput != INDEX_NONE;
	const int32 Count = Surface.NumericInputs.Num();
	if ((!bLit && !bAdditive && Surface.Kind != SurfaceIR::EKind::UnlitColor) || (!Count && !bScalar && !bVector) ||
	    (Count && (bVector || bScalar || Count > SurfaceIR::MaxNumericInputs || FirstInputIndex < 0 ||
	               FirstInputIndex > int32(MAX_uint16) - (Count - 1))) ||
	    (bScalar && (!bLit || !Surface.Nodes.IsValidIndex(Surface.ScalarInput))) ||
	    (bVector && !Surface.Nodes.IsValidIndex(Surface.VectorInput)) ||
	    (bScalar && bVector &&
	     (VectorParameterIndex == ScalarParameterIndex || Surface.VectorInput == Surface.ScalarInput)))
	{
		Error = TEXT("Invalid numeric surface preshader bindings.");
		return false;
	}

	// The IR validates graph order, divisors, square root domains
	// and finite defaults. Keep parameter reads live in the program.
	SurfaceIR::FValues Defaults;
	if (!SurfaceIR::Evaluate(Surface, FeatureLevel, QualityLevel, Defaults, Error))
	{
		return false;
	}
	const int32 Feature = FeatureLevel == TEXT("ES3_1") ? 1 : FeatureLevel == TEXT("SM5") ? 2 : 3;
	SurfacePreshader::FCompiler Compiler(Surface, Feature, (QualityLevel + 1) % 5, VectorParameterIndex,
	                                     ScalarParameterIndex, FirstInputIndex);
	TArray<uint8> Color;
	TArray<uint8> Roughness;
	if (!Compiler.Compile(Surface.Color, true, Color) ||
	    (bLit && !Compiler.Compile(Surface.Roughness, false, Roughness)))
	{
		Error = TEXT("Surface preshader exceeds its expression budget or has invalid operands.");
		return false;
	}
	ColorCode = MoveTemp(Color);
	RoughnessCode = MoveTemp(Roughness);
	return true;
}
} // namespace ModContent::MaterialMaps
