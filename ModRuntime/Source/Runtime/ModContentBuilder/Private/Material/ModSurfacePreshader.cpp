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

/// A pending node or an arithmetic instruction following its operands.
struct FStep
{
	int32 Node;
	EOpcode Opcode = EOpcode::Nop;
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
		Pending.Add({Root});
		int32 Remaining = MaxSteps;
		while (!Pending.IsEmpty())
		{
			if (--Remaining < 0 || Stack.Num() > MaxStack || Pending.Num() > 6 * SurfaceIR::MaxNodes)
			{
				return false;
			}
			const FStep Step = Pending.Pop(EAllowShrinking::No);
			if (Step.Opcode == EOpcode::Nop ? !Expand(Step.Node) : !Binary(Step.Opcode))
			{
				return false;
			}
		}
		if (Stack.Num() != 1 || (!bColor && Stack[0].Width != 1))
		{
			return false;
		}
		if (bColor && Stack[0].Width != 3)
		{
			WriteRgb(Stack[0].Width);
		}
		Out = MoveTemp(Code);
		return true;
	}

private:
	void WriteRgb(int32 Width)
	{
		// The interpreter consumes the result width and all four source
		// indices even when the destination contains only three floats.
		Code.Add(uint8(EOpcode::ComponentSwizzle));
		Code.Add(3);
		Code.Add(0);
		Code.Add(Width == 1 ? 0 : 1);
		Code.Add(Width == 1 ? 0 : 2);
		Code.Add(0);
	}

	bool ReadParameter(int32 Index, bool bVector)
	{
		if (Index < 0 || Index > MAX_uint16)
		{
			return false;
		}
		Code.Add(uint8(EOpcode::Parameter));
		Code.Add(uint8(Index));
		Code.Add(uint8(Index >> 8));
		if (bVector)
		{
			// A vector parameter occupies four floats in the host table.
			// Output zero of the material expression selects only RGB.
			WriteRgb(4);
		}
		Stack.Add({bVector ? 3 : 1, true});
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
		// A validated constant divisor is safe across instance changes.
		if ((Op == EOpcode::Div && B.bDynamic) || (A.Width != B.Width && A.Width != 1 && B.Width != 1))
		{
			return false;
		}
		A.Width = FMath::Max(A.Width, B.Width);
		A.bDynamic = A.bDynamic || B.bDynamic;
		Code.Add(uint8(Op));
		return true;
	}

	bool Expand(int32 Index)
	{
		if (!Surface.Nodes.IsValidIndex(Index))
		{
			return false;
		}
		const FNode& Node = Surface.Nodes[Index];
		// The portable table is in node order. Its position, independent
		// of the material cache's set order, selects the appended entry.
		if (!Surface.NumericInputs.IsEmpty())
		{
			const int32 Position = Algo::LowerBoundBy(Surface.NumericInputs, Index, &SurfaceIR::FNumericInput::Node);
			if (Surface.NumericInputs.IsValidIndex(Position) && Surface.NumericInputs[Position].Node == Index)
			{
				return (Node.Op == EOperation::Scalar || Node.Op == EOperation::RGBA) &&
				       ReadParameter(FirstInput + Position, Node.Op == EOperation::RGBA);
			}
		}
		if (Index == Surface.VectorInput)
		{
			return Node.Op == EOperation::RGBA && ReadParameter(VectorIndex, true);
		}
		if (Index == Surface.ScalarInput)
		{
			return Node.Op == EOperation::Scalar && ReadParameter(ScalarIndex, false);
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
	const bool bVector = Surface.VectorInput != INDEX_NONE;
	const bool bScalar = Surface.ScalarInput != INDEX_NONE;
	const int32 Count = Surface.NumericInputs.Num();
	if ((!bLit && Surface.Kind != SurfaceIR::EKind::UnlitColor) || (!Count && !bScalar && !bVector) ||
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

	// Reuse the IR's typed evaluator for graph order, literal division
	// and finite defaults. Its output must never replace parameter reads.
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
