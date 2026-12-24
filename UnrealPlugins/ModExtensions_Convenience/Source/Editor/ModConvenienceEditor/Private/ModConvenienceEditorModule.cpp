// Copyright (c) 2026 Nelaric Contributors
/** @file ModConvenienceEditorModule.cpp
 * @brief Offers writable Blueprint member names on Bind Content Variable.
 */
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "ModContentSlotLibrary.h"
#include "Modules/ModuleManager.h"
#include "SGraphPinNameList.h"
#include "UObject/UnrealType.h"

namespace Mod::Convenience
{
/// Limits the member selector to the variable input of our binding node.
class FContentVariablePinFactory final : public FGraphPanelPinFactory
{
public:
	TSharedPtr<SGraphPin> CreatePin(UEdGraphPin* Pin) const override
	{
		if (Pin->PinName != TEXT("Variable") || Pin->Direction != EGPD_Input)
		{
			return nullptr;
		}
		const auto* Call = Cast<UK2Node_CallFunction>(Pin->GetOwningNode());
		const UFunction* Function = Call ? Call->GetTargetFunction() : nullptr;
		if (!Function || Function->GetOuter() != UModContentSlotLibrary::StaticClass() ||
		    Function->GetFName() != GET_FUNCTION_NAME_CHECKED(UModContentSlotLibrary, BindContentVariable))
		{
			return nullptr;
		}
		const auto* Blueprint = Call->GetTypedOuter<UBlueprint>();
		if (!Blueprint || !Blueprint->SkeletonGeneratedClass)
		{
			return nullptr;
		}

		TArray<TSharedPtr<FName>> Names;
		for (TFieldIterator<FObjectProperty> Field(Blueprint->SkeletonGeneratedClass); Field; ++Field)
		{
			if (UModContentSlotLibrary::CanBindVariable(**Field))
			{
				Names.Add(MakeShared<FName>(Field->GetFName()));
			}
		}
		Names.Sort([](const TSharedPtr<FName>& A, const TSharedPtr<FName>& B) { return A->LexicalLess(*B); });
		return SNew(SGraphPinNameList, Pin, Names);
	}
};

class FModConvenienceEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		Factory = MakeShared<FContentVariablePinFactory>();
		FEdGraphUtilities::RegisterVisualPinFactory(Factory);
	}

	void ShutdownModule() override
	{
		FEdGraphUtilities::UnregisterVisualPinFactory(Factory);
		Factory.Reset();
	}

private:
	TSharedPtr<FGraphPanelPinFactory> Factory;
};
} // namespace Mod::Convenience

IMPLEMENT_MODULE(Mod::Convenience::FModConvenienceEditorModule, ModConvenienceEditor)
