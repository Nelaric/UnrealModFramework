// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfacePreshader.cpp
 * @brief Lowers numeric surface expressions to UE 5.6 preshader opcodes.
 * @details Switches use the same target selection as the default values.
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
	FCompiler(const SurfaceIR::FProgram& InSurface, SurfaceIR::FPermutation InPermutation, int32 InFirstInput)
	    : Surface(InSurface), Permutation(InPermutation), FirstInput(InFirstInput)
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
		if (bColor && SurfaceIR::UsesTint(Surface.Kind))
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

	bool CompileLighting(int32 Role, TArray<uint8>& Out)
	{
		Stack.Reset();
		FNode Constant;
		if (Role == SurfaceIR::LitEmission)
		{
			int32 Remaining = MaxSteps - 2;
			if (!EmitRoot(Surface.AlternateColor, Remaining) || Stack.Last().Width == 2)
			{
				return false;
			}
			if (Stack.Last().Width != 3)
			{
				Stack.Last().Width = WriteSwizzle(RgbMask, Stack.Last().Width == 1);
			}
			Constant.Literal.R = (Surface.DeclaredFlags() & SurfaceIR::EmissiveSample) ? 1.f : 0.f;
			if (!Literal(Constant) || !Binary(EOpcode::AppendVector))
			{
				return false;
			}
		}
		else
		{
			Constant.Op = EOperation::RGBA;
			Constant.Literal = FLinearColor(0.f, 0.f, 0.f, 0.f);
			if (!Literal(Constant))
			{
				return false;
			}
		}
		Out = MoveTemp(Code);
		return true;
	}

	bool CompileTransform(int32 Root, bool bTree, TArray<uint8>& Out)
	{
		Stack.Reset();
		int32 Remaining = MaxSteps;
		if (!EmitRoot(Root, Remaining) || Stack.Last().Width != 4)
		{
			return false;
		}
		if (bTree && Stack.Last().bDynamic)
		{
			// The vertex shader takes integer modes. Keep instance changes
			// inside the supported enums before the float-to-int conversion.
			FNode Limit;
			Limit.Op = EOperation::RGBA;
			Limit.Literal = FLinearColor(0.f, 0.f, 0.f, 0.f);
			if (Remaining < SurfaceIR::TreeModeSteps || !Literal(Limit) || !Binary(EOpcode::Max))
			{
				return false;
			}
			Limit.Literal = FLinearColor(4.f, 6.f, 1.f, 1.f);
			if (!Literal(Limit) || !Binary(EOpcode::Min))
			{
				return false;
			}
			Code.Add(uint8(EOpcode::Trunc));
		}
		Out = MoveTemp(Code);
		return true;
	}

	// UE 5.6 writes the clip property as a five-decimal shader
	// literal. Keep the original float in the package for validation.
	bool CompileMaskClip(float Value, TArray<uint8>& Out)
	{
		Stack.Reset();
		FNode Clip;
		Clip.Op = EOperation::RGBA;
		Clip.Literal = SurfaceIR::DefaultTransform(SurfaceIR::MaskClip);
		Clip.Literal.R = FCString::Atof(*FString::Printf(TEXT("%.5f"), Value));
		if (!Literal(Clip))
		{
			return false;
		}
		Out = MoveTemp(Code);
		return true;
	}

	// Preserve UE's time coordinate and evaluate the row uniform on
	// each instance update. The installed vector consumes four lanes.
	bool CompileAtlas(const SurfaceIR::FAtlasInput& Input, TArray<uint8>& Out)
	{
		Stack.Reset();
		int32 Remaining = MaxSteps - SurfaceIR::AtlasSteps;
		int32 RowSteps = 1;
		const auto Constant = [this](float Value)
		{
			FNode Node;
			Node.Literal.R = Value;
			return Literal(Node);
		};
		if (!EmitRoot(Input.Time, Remaining) || Stack.Last().Width != 1 || !EmitRoot(Input.Row, RowSteps) ||
		    Stack.Last().Width != 1 || !Constant(0.5f) || !Binary(EOpcode::Add) || !Constant(float(Input.Height)) ||
		    !Binary(EOpcode::Div) || !Binary(EOpcode::AppendVector) || !Constant(0.f) ||
		    !Binary(EOpcode::AppendVector) || !Constant(0.f) || !Binary(EOpcode::AppendVector))
		{
			return false;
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
		case EOpcode::Fractional:
			if (!Input.bDynamic)
			{
				return true;
			}
			break;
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
		case EOperation::VirtualTexture:
		case EOperation::ShadingPath:
		{
			Pending.Add({SurfaceIR::SelectInput(Node, Permutation)});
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
		case EOperation::Periodic:
			return QueueUnary(Index, EOpcode::Fractional);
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
	const SurfaceIR::FPermutation Permutation;
	const int32 FirstInput;
	TArray<FStep, TInlineAllocator<32>> Pending;
	TArray<FOperand, TInlineAllocator<16>> Stack;
	TArray<uint8> Code;
};
} // namespace SurfacePreshader

bool CompileSurfacePreshaders(const SurfaceIR::FProgram& Surface, const SurfaceIR::FTarget& Target, int32 QualityLevel,
                              int32 FirstInputIndex, TArray<uint8>& ColorCode, TArray<uint8>& RoughnessCode,
                              TArray<uint8>& AtlasCode, TArray<uint8> (&TransformCode)[SurfaceIR::TransformCount],
                              FString& Error)
{
	const bool bLit = Surface.Kind == SurfaceIR::EKind::Lit;
	const bool bAdditive = SurfaceIR::UsesTint(Surface.Kind) && Surface.Opacity != INDEX_NONE;
	const int32 Count = Surface.NumericInputs.Num();
	if ((!bLit && !bAdditive && Surface.Kind != SurfaceIR::EKind::UnlitColor) || (!Count && !Surface.HasTransforms()) ||
	    Count > SurfaceIR::MaxNumericInputs || FirstInputIndex < 0 || FirstInputIndex > int32(MAX_uint16) - (Count - 1))
	{
		Error = TEXT("Invalid numeric surface preshader bindings.");
		return false;
	}

	// The IR validates graph order, divisors, square root domains
	// and finite defaults. Keep parameter reads live in the program.
	SurfaceIR::FValues Defaults;
	if (!SurfaceIR::Evaluate(Surface, Target, QualityLevel, Defaults, Error))
	{
		return false;
	}
	const auto Pins = Target.Permutation(QualityLevel);
	const auto Coordinates = Surface.SelectTexture(0, Pins).Atlas;
	SurfacePreshader::FCompiler Compiler(Surface, Pins, FirstInputIndex);
	TArray<uint8> Color;
	TArray<uint8> Roughness;
	TArray<uint8> Atlas;
	if (!Compiler.Compile(Surface.Color, true, Color) ||
	    (bLit && !Compiler.Compile(Surface.Roughness, false, Roughness)) ||
	    (Coordinates.IsSet() && !Compiler.CompileAtlas(Coordinates, Atlas)))
	{
		Error = TEXT("Surface preshader exceeds its expression budget or has invalid operands.");
		return false;
	}
	TArray<uint8> Transforms[SurfaceIR::TransformCount];
	for (int32 Role = 0; Role < SurfaceIR::TransformRootCount; ++Role)
	{
		// The selected atlas computes its own coordinates. The same
		// color role may use a transformed ordinary image at another quality.
		const bool bAtlasColor =
		    Role < SurfaceIR::TreeControl && !(Role % SurfaceIR::TextureRoleCount) && Coordinates.IsSet();
		const int32 Root = Surface.ActiveTransform(Role);
		if (!bAtlasColor && Root != INDEX_NONE &&
		    !Compiler.CompileTransform(Root, Role == SurfaceIR::TreeControl, Transforms[Role]))
		{
			Error = TEXT("Invalid texture coordinate, vertex offset or opacity mask.");
			return false;
		}
	}
	if ((Surface.UsesLitEmission() &&
	     !Compiler.CompileLighting(SurfaceIR::LitEmission, Transforms[SurfaceIR::LitEmission])) ||
	    (Surface.BypassesPrimaryColor() &&
	     !Compiler.CompileLighting(SurfaceIR::TintSample, Transforms[SurfaceIR::TintSample])))
	{
		Error = TEXT("Cannot specialize the base color and emissive inputs.");
		return false;
	}
	if (!Surface.HasInactiveMask() && Surface.ClipValue != SurfaceIR::DefaultMaskClip &&
	    !Compiler.CompileMaskClip(Surface.ClipValue, Transforms[SurfaceIR::MaskClip]))
	{
		Error = TEXT("Invalid opacity mask clip value.");
		return false;
	}
	for (int32 Role = 0; Role < SurfaceIR::TransformCount; ++Role)
	{
		TransformCode[Role] = MoveTemp(Transforms[Role]);
	}
	ColorCode = MoveTemp(Color);
	RoughnessCode = MoveTemp(Roughness);
	AtlasCode = MoveTemp(Atlas);
	return true;
}
} // namespace ModContent::MaterialMaps
