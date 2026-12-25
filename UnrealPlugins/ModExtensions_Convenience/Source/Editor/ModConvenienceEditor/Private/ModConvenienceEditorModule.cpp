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

#define LOCTEXT_NAMESPACE "ModContentSlotAssets"

namespace Mod::Convenience
{
/// Displays translated asset choices while keeping the binding metadata as the pin value.
class SAssetTypePin final : public SGraphPinNameList
{
protected:
	TSharedRef<SWidget> GetDefaultValueWidget() override
	{
		const FName Value(*GraphPinObj->GetDefaultAsString());
		const auto* Selected =
		    NameList.FindByPredicate([Value](const TSharedPtr<FName>& Name) { return *Name == Value; });
		return SAssignNew(ComboBox, SNameComboBox)
		    .ContentPadding(FMargin(6.0f, 2.0f))
		    .OptionsSource(&NameList)
		    .InitiallySelectedItem(Selected ? *Selected : nullptr)
		    .OnGetNameLabelForItem_Static(&AssetLabel)
		    .OnSelectionChanged_Lambda([this](TSharedPtr<FName> Name, ESelectInfo::Type Type)
		                               { ComboBoxSelectionChanged(Name, Type); })
		    .Visibility(this, &SAssetTypePin::GetDefaultValueVisibility);
	}

private:
	static FString AssetLabel(TSharedPtr<FName> Name)
	{
		static const TMap<FName, FText> Labels{
		    {TEXT("Auto"), LOCTEXT("Auto", "Automatic")},
		    {TEXT("Variable"), LOCTEXT("Variable", "Variable")},
		    {TEXT("Skeletal Mesh"), LOCTEXT("SkeletalMesh", "Skeletal Mesh")},
		    {TEXT("Static Mesh"), LOCTEXT("StaticMesh", "Static Mesh")},
		    {TEXT("Animation"), LOCTEXT("Animation", "Animation")},
		    {TEXT("Material"), LOCTEXT("Material", "Material")},
		    {TEXT("Material (Index)"), LOCTEXT("MaterialIndex", "Material (Index)")},
		    {TEXT("Material (Name)"), LOCTEXT("MaterialName", "Material (Name)")},
		    {TEXT("Texture"), LOCTEXT("Texture", "Texture")},
		    {TEXT("Texture 2D"), LOCTEXT("Texture2D", "Texture 2D")},
		    {TEXT("Sound"), LOCTEXT("Sound", "Sound")},
		    {TEXT("Particle System"), LOCTEXT("ParticleSystem", "Particle System")},
		    {TEXT("Niagara System"), LOCTEXT("NiagaraSystem", "Niagara System")},
		};
		const FText* Label = Labels.Find(*Name);
		return Label ? Label->ToString() : Name->ToString();
	}
};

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
			return SNew(SAssetTypePin, Pin, Node->GetAssetChoices());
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

#undef LOCTEXT_NAMESPACE
