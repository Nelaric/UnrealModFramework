// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceFunctions.cpp
 * @brief Binds function arguments and output identities without editing shared UE graphs.
 */
#include "ModSurfaceFunctions.h"

#include "Material/ModSurfaceProgram.h"
#include "MaterialCachedData.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunction.h"

namespace Mod::Editor::SurfaceCompilation
{
namespace
{
bool ReadExpressions(FInvocation& Frame, TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions, int32& Remaining)
{
	if (Expressions.Num() > Remaining)
	{
		return false;
	}
	Remaining -= Expressions.Num();
	for (const UMaterialExpression* Expression : Expressions)
	{
		if (!IsValid(Expression) || Frame.Members.Contains(Expression))
		{
			return false;
		}
		Frame.Members.Add(Expression);
	}
	return true;
}
} // namespace

bool FFunctionGraph::Initialize(const UMaterial& Material)
{
	Remaining = ModContent::SurfaceIR::MaxNodes;
	const auto& Cache = Material.GetCachedExpressionData();
	if (Cache.FunctionInfos.Num() > Remaining || !ReadExpressions(Root, Material.GetExpressions(), Remaining))
	{
		return false;
	}
	for (const FMaterialFunctionInfo& Info : Cache.FunctionInfos)
	{
		UMaterialFunctionInterface* Function = Info.Function.Get();
		if (!IsValid(Function) || Function->GetClass() != UMaterialFunction::StaticClass() ||
		    Function->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad | RF_Transient | RF_ClassDefaultObject) ||
		    !Function->IsAsset() || Function->GetMaterialFunctionUsage() != EMaterialFunctionUsage::Default ||
		    !Info.StateId.IsValid() || Info.StateId != Function->StateId)
		{
			return false;
		}
		Dependencies.Add(Function);
	}
	return true;
}

bool FFunctionGraph::Link(const UMaterialExpressionMaterialFunctionCall& Call, FInvocation& Frame)
{
	const auto* Function = static_cast<const UMaterialFunction*>(Call.MaterialFunction.Get());
	int32 Depth = 0;
	for (const FInvocation* Outer = Current; Outer; Outer = Outer->Caller)
	{
		if (Outer->Function == Function || ++Depth > 64)
		{
			return false;
		}
	}
	if (!Function->UMaterialFunctionInterface::GetEditorOnlyData() ||
	    !ReadExpressions(Frame, Function->GetExpressions(), Remaining) ||
	    Call.FunctionInputs.Num() + Call.FunctionOutputs.Num() > Frame.Members.Num())
	{
		return false;
	}
	Frame.Caller = Current;
	Frame.Function = Function;
	TSet<FGuid> Ids;
	for (const FFunctionExpressionInput& Pin : Call.FunctionInputs)
	{
		const auto* Formal = Pin.ExpressionInput.Get();
		if (!Frame.Members.Contains(Formal) || !Formal->Id.IsValid() || Formal->Id != Pin.ExpressionInputId ||
		    Ids.Contains(Formal->Id) || (Pin.Input.Expression && !Current->Members.Contains(Pin.Input.Expression)))
		{
			return false;
		}
		Ids.Add(Formal->Id);
		Frame.Arguments.Add(Formal, &Pin.Input);
	}
	for (const FFunctionExpressionOutput& Pin : Call.FunctionOutputs)
	{
		const auto* Output = Pin.ExpressionOutput.Get();
		if (!Frame.Members.Contains(Output) || !Output->Id.IsValid() || Output->Id != Pin.ExpressionOutputId ||
		    Ids.Contains(Output->Id))
		{
			return false;
		}
		Ids.Add(Output->Id);
	}
	Reached.Add(Function);
	return true;
}

const FExpressionInput* FFunctionGraph::Enter(const UMaterialExpressionMaterialFunctionCall& Call,
                                              const FExpressionInput& Pin)
{
	if (!Dependencies.Contains(Call.MaterialFunction.Get()) || !Call.FunctionOutputs.IsValidIndex(Pin.OutputIndex) ||
	    Pin.Mask || Pin.MaskR || Pin.MaskG || Pin.MaskB || Pin.MaskA)
	{
		return nullptr;
	}
	auto& Frame = Current->Calls.FindOrAdd(&Call);
	if (!Frame)
	{
		Frame = MakeUnique<FInvocation>();
		if (!Link(Call, *Frame))
		{
			Frame.Reset();
			return nullptr;
		}
	}
	Current = Frame.Get();
	return &Call.FunctionOutputs[Pin.OutputIndex].ExpressionOutput->A;
}

const FExpressionInput* FFunctionGraph::Bind(const UMaterialExpressionFunctionInput& Input)
{
	const FExpressionInput* Argument = Current->Arguments.FindRef(&Input);
	if (!Argument)
	{
		return nullptr;
	}
	if (!Argument->Expression)
	{
		return Input.bUsePreviewValueAsDefault ? &Input.Preview : nullptr;
	}
	Current = Current->Caller;
	return Argument;
}

bool FFunctionGraph::Complete() const
{
	return Reached.Num() == Dependencies.Num();
}
} // namespace Mod::Editor::SurfaceCompilation
