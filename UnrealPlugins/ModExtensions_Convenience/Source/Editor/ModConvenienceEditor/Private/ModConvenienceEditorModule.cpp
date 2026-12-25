// Copyright (c) 2026 Nelaric Contributors
/** @file ModConvenienceEditorModule.cpp
 * @brief Supplies asset and variable choices on Bind Content Slot.
 */
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "K2Node_BindContentSlot.h"
#include "ModContentSlotLibrary.h"
#include "Modules/ModuleManager.h"
#include "SGraphPinNameList.h"
#include "UObject/UnrealType.h"

namespace Mod::Convenience
{
/// Offers choices for the currently connected target.
class FContentSlotPinFactory final : public FGraphPanelPinFactory
{
public:
	TSharedPtr<SGraphPin> CreatePin(UEdGraphPin* Pin) const override
	{
		const auto* Node = Cast<UK2Node_BindContentSlot>(Pin->GetOwningNode());
		if (!Node || Pin->Direction != EGPD_Input)
		{
			return nullptr;
		}
		if (Pin->PinName == TEXT("AssetType"))
		{
			return SNew(SGraphPinNameList, Pin, Node->GetAssetChoices());
		}
		if (Pin->PinName != TEXT("Variable"))
		{
			return nullptr;
		}
		const auto* OwnerClass = Node->GetVariableOwnerClass();
		if (!OwnerClass)
		{
			return nullptr;
		}
		TArray<TSharedPtr<FName>> Names;
		for (TFieldIterator<FObjectProperty> Field(OwnerClass); Field; ++Field)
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
		Factory = MakeShared<FContentSlotPinFactory>();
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
