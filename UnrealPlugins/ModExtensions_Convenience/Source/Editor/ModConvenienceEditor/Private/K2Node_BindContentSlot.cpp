// Copyright (c) 2026 Nelaric Contributors
/** @file K2Node_BindContentSlot.cpp
 * @brief Infers content slot pins and compiles one typed runtime call.
 */
#include "K2Node_BindContentSlot.h"

#include "BlueprintActionDatabaseRegistrar.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNodeUtils.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/CompilerResultsLog.h"
#include "KismetCompiler.h"
#include "ModContentSlotLibrary.h"
#if MODCONVENIENCE_WITH_NIAGARA
#include "ModNiagaraContentSlot.h"
#endif
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "ModBindContentSlot"

namespace Mod::Convenience
{
namespace
{
const FName TargetPinName(TEXT("Target"));
const FName AssetPinName(TEXT("AssetType"));
const FName Automatic(TEXT("Auto"));
const FName AssetMetadata(TEXT("ModSlotAsset"));
const FName AlternateMetadata(TEXT("ModSlotAlternate"));

UClass* LinkedClass(const UEdGraphPin* Target)
{
	if (!Target || Target->LinkedTo.IsEmpty())
	{
		return nullptr;
	}
	const auto& Type = Target->LinkedTo[0]->PinType;
	if (Type.PinSubCategory == UEdGraphSchema_K2::PSC_Self)
	{
		auto* Blueprint = Target->GetOwningNode()->GetTypedOuter<UBlueprint>();
		return Blueprint ? Blueprint->SkeletonGeneratedClass.Get() : nullptr;
	}
	return Cast<UClass>(Type.PinSubCategoryObject.Get());
}

UClass* Receiver(const UFunction& Function)
{
	return FindFProperty<FObjectProperty>(&Function, TargetPinName)->PropertyClass.Get();
}

FName AssetName(const UFunction& Function)
{
	return FName(*Function.GetMetaData(AssetMetadata));
}

// A skeletal mesh can also be a material receiver. Prefer its own default
// over inherited properties and the general writable-member binding.
TArray<UFunction*> Bindings(const UEdGraphPin* Target)
{
	UClass* Class = LinkedClass(Target);
	if (!Class)
	{
		Class = UObject::StaticClass();
	}
	TArray<UFunction*> Matches;
	auto Collect = [&Matches, Class](UClass* Library)
	{
		for (TFieldIterator<UFunction> It(Library, EFieldIterationFlags::None); It; ++It)
		{
			if (It->HasMetaData(AssetMetadata) && Class->IsChildOf(Receiver(**It)))
			{
				Matches.Add(*It);
			}
		}
	};
	Collect(UModContentSlotLibrary::StaticClass());
#if MODCONVENIENCE_WITH_NIAGARA
	Collect(UModNiagaraContentSlotLibrary::StaticClass());
#endif
	Matches.Sort(
	    [](const UFunction& A, const UFunction& B)
	    {
		    UClass* Left = Receiver(A);
		    UClass* Right = Receiver(B);
		    if (Left != Right)
		    {
			    return Left->IsChildOf(Right);
		    }
		    return !A.HasMetaData(AlternateMetadata) && B.HasMetaData(AlternateMetadata);
	    });
	return Matches;
}

UFunction* Choose(const TArray<UFunction*>& Matches, FName Choice)
{
	for (UFunction* Function : Matches)
	{
		if (Choice == Automatic || AssetName(*Function) == Choice)
		{
			return Function;
		}
	}
	return nullptr;
}
} // namespace
} // namespace Mod::Convenience

void UK2Node_BindContentSlot::GetMenuActions(FBlueprintActionDatabaseRegistrar& ActionRegistrar) const
{
	if (ActionRegistrar.IsOpenForRegistration(GetClass()))
	{
		ActionRegistrar.AddBlueprintAction(GetClass(), UBlueprintNodeSpawner::Create(GetClass()));
	}
}

FText UK2Node_BindContentSlot::GetMenuCategory() const
{
	return LOCTEXT("Category", "Mod|Content Slots");
}

FText UK2Node_BindContentSlot::GetNodeTitle(ENodeTitleType::Type) const
{
	FNodeTextCache Title;
	Title.SetCachedText(LOCTEXT("Title", "Bind Content Slot"), this);
	return Title.GetCachedText();
}

FText UK2Node_BindContentSlot::GetTooltipText() const
{
	return LOCTEXT("Tooltip", "Connect a component or widget, or select a writable variable on Self. Leave both events "
	                          "empty to apply changes automatically. Connect one event to control application.");
}

UFunction* UK2Node_BindContentSlot::GetBindingFunction() const
{
	using namespace Mod::Convenience;
	const auto* Choice = FindPin(AssetPinName);
	return Choose(Bindings(FindPin(TargetPinName)), Choice ? FName(*Choice->DefaultValue) : Automatic);
}

TArray<TSharedPtr<FName>> UK2Node_BindContentSlot::GetAssetChoices() const
{
	using namespace Mod::Convenience;
	TArray<TSharedPtr<FName>> Names;
	Names.Add(MakeShared<FName>(Automatic));
	for (const UFunction* Function : Bindings(FindPin(TargetPinName)))
	{
		Names.Add(MakeShared<FName>(AssetName(*Function)));
	}
	return Names;
}

UClass* UK2Node_BindContentSlot::GetVariableOwnerClass() const
{
	const auto* Target = FindPin(Mod::Convenience::TargetPinName);
	if (Target && !Target->LinkedTo.IsEmpty())
	{
		return Mod::Convenience::LinkedClass(Target);
	}
	const auto* Blueprint = GetTypedOuter<UBlueprint>();
	return Blueprint ? Blueprint->SkeletonGeneratedClass.Get() : nullptr;
}

void UK2Node_BindContentSlot::AllocateDefaultPins()
{
	CreateBindingPins(nullptr, Mod::Convenience::Automatic);
}

void UK2Node_BindContentSlot::ReallocatePinsDuringReconstruction(TArray<UEdGraphPin*>& OldPins)
{
	using namespace Mod::Convenience;
	const UEdGraphPin* Target = nullptr;
	FName Choice = Automatic;
	for (const auto* Pin : OldPins)
	{
		if (Pin->PinName == TargetPinName)
		{
			Target = Pin;
		}
		else if (Pin->PinName == AssetPinName)
		{
			Choice = FName(*Pin->DefaultValue);
		}
	}
	CreateBindingPins(Target, Choice);
}

void UK2Node_BindContentSlot::CreateBindingPins(const UEdGraphPin* Target, FName Choice)
{
	using namespace Mod::Convenience;
	using FSchema = UEdGraphSchema_K2;
	const auto* K2 = GetDefault<FSchema>();
	CreatePin(EGPD_Input, FSchema::PC_Exec, FSchema::PN_Execute);
	CreatePin(EGPD_Output, FSchema::PC_Exec, FSchema::PN_Then);
	auto* Input = CreatePin(EGPD_Input, FSchema::PC_Object, UObject::StaticClass(), TargetPinName);
	Input->PinFriendlyName = LOCTEXT("Target", "Target");
	Input->bDefaultValueIsIgnored = true;
	const auto Matches = Bindings(Target);
	auto* Asset = CreatePin(EGPD_Input, FSchema::PC_Name, AssetPinName);
	Asset->PinFriendlyName = LOCTEXT("AssetType", "Asset Type");
	Asset->bNotConnectable = true;
	Asset->bHidden = Matches.Num() <= 1;
	K2->SetPinAutogeneratedDefaultValue(Asset, Automatic.ToString());

	UFunction* Function = Choose(Matches, Choice);
	if (!Function)
	{
		return;
	}
	for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		if (It->GetFName() == TargetPinName)
		{
			continue;
		}
		FEdGraphPinType Type;
		if (!K2->ConvertPropertyToPinType(*It, Type))
		{
			continue;
		}
		const bool bResult = It->HasAnyPropertyFlags(CPF_ReturnParm);
		auto* Pin = CreatePin(bResult ? EGPD_Output : EGPD_Input, Type, It->GetFName());
		if (bResult)
		{
			Pin->PinFriendlyName = LOCTEXT("Slot", "Slot");
		}
		else
		{
			Pin->PinFriendlyName = It->GetDisplayNameText();
			K2->SetPinAutogeneratedDefaultValueBasedOnType(Pin);
			Pin->bAdvancedView = Pin->PinName == TEXT("OnChangedSimple");
		}
	}
	if (AdvancedPinDisplay == ENodeAdvancedPins::NoPins)
	{
		AdvancedPinDisplay = ENodeAdvancedPins::Hidden;
	}
}

void UK2Node_BindContentSlot::NotifyPinConnectionListChanged(UEdGraphPin* Pin)
{
	using namespace Mod::Convenience;
	Super::NotifyPinConnectionListChanged(Pin);
	if (Pin && Pin->PinName == TargetPinName)
	{
		if (!GetBindingFunction())
		{
			FindPinChecked(AssetPinName)->DefaultValue = Automatic.ToString();
		}
		ReconstructNode();
	}
}

void UK2Node_BindContentSlot::PinDefaultValueChanged(UEdGraphPin* Pin)
{
	Super::PinDefaultValueChanged(Pin);
	if (Pin && Pin->PinName == Mod::Convenience::AssetPinName)
	{
		ReconstructNode();
	}
}

void UK2Node_BindContentSlot::ExpandNode(FKismetCompilerContext& CompilerContext, UEdGraph* SourceGraph)
{
	using namespace Mod::Convenience;
	Super::ExpandNode(CompilerContext, SourceGraph);
	UFunction* Function = GetBindingFunction();
	if (!Function)
	{
		CompilerContext.MessageLog.Error(*LOCTEXT("BadChoice", "Select a supported asset type for @@.").ToString(),
		                                 this);
		BreakAllNodeLinks();
		return;
	}
	if (!FindPinChecked(TEXT("OnChanged"))->LinkedTo.IsEmpty() &&
	    !FindPinChecked(TEXT("OnChangedSimple"))->LinkedTo.IsEmpty())
	{
		CompilerContext.MessageLog.Error(*LOCTEXT("TwoCallbacks", "Connect only one change event on @@.").ToString(),
		                                 this);
		BreakAllNodeLinks();
		return;
	}
	auto* Call = CompilerContext.SpawnIntermediateNode<UK2Node_CallFunction>(this, SourceGraph);
	Call->SetFromFunction(Function);
	Call->AllocateDefaultPins();
	for (UEdGraphPin* Pin : Pins)
	{
		if (Pin->bOrphanedPin || Pin->PinName == AssetPinName)
		{
			continue;
		}
		// Preserve the function's DefaultToSelf and AutoCreateRefTerm defaults.
		if (Pin->LinkedTo.IsEmpty() &&
		    (Pin->PinName == TargetPinName || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Delegate))
		{
			continue;
		}
		if (auto* Destination = Call->FindPin(Pin->PinName, Pin->Direction))
		{
			CompilerContext.MovePinLinksToIntermediate(*Pin, *Destination);
		}
	}
	BreakAllNodeLinks();
}

#undef LOCTEXT_NAMESPACE
