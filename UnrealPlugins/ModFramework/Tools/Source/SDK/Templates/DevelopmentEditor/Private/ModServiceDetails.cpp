// Copyright (c) 2026 Nelaric Contributors
// Service declarations are author-only metadata. Runtime lookup uses the signed projection embedded in the package.
#include "ModServiceNode.h"

#include "BlueprintActionDatabase.h"
#include "BlueprintEditorModule.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "DirectoryWatcherModule.h"
#include "Engine/Blueprint.h"
#include "HAL/FileManager.h"
#include "IDetailCustomization.h"
#include "IDirectoryWatcher.h"
#include "K2Node_FunctionEntry.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/Paths.h"
#include "Packaging/ModAuthorServices.h"
#include "Packaging/ModReflectedService.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ModServiceDetails"

namespace Mod::Editor
{
namespace
{
FDelegateHandle DetailsHandle, WatchHandle;
FString WatchedDirectory;
constexpr auto PublishedKey = TEXT("ModService");
constexpr auto AsyncKey = TEXT("ModServiceAsync");
constexpr auto NameKey = TEXT("ModServiceName");
constexpr auto InterfaceKey = TEXT("ModServiceImplements");

FString Setting(const UEdGraph& Graph, const TCHAR* Key)
{
	return Graph.GetPackage()->GetMetaData().GetValue(&Graph, Key);
}

void SetSetting(UEdGraph* Graph, const TCHAR* Key, const FString& Value)
{
	if (IsValid(Graph))
	{
		Graph->Modify();
		Graph->GetPackage()->GetMetaData().SetValue(Graph, Key, *Value);
		Graph->MarkPackageDirty();
	}
}

class FServiceDetails final : public IDetailCustomization
{
public:
	void CustomizeDetails(IDetailLayoutBuilder& Builder) override
	{
		const auto& Selection = Builder.GetSelectedObjects();
		if (Selection.Num() != 1)
		{
			return;
		}
		UEdGraph* Graph = Cast<UEdGraph>(Selection[0].Get());
		if (const auto* Node = Cast<UK2Node_FunctionEntry>(Selection[0].Get()))
		{
			Graph = Node->GetGraph();
		}
		const auto* Blueprint = Graph ? FBlueprintEditorUtils::FindBlueprintForGraph(Graph) : nullptr;
		if (!Blueprint || !Blueprint->FunctionGraphs.Contains(Graph))
		{
			return;
		}
		const TWeakObjectPtr<UEdGraph> Target(Graph);
		auto& Section = Builder.EditCategory(TEXT("Mod Service"), LOCTEXT("Category", "Mod Service"));
		const auto Option = [&](const TCHAR* Key, const FText& Label)
		{
			Section.AddCustomRow(Label).NameContent()[SNew(STextBlock).Text(Label)].ValueContent()
			    [SNew(SCheckBox)
			         .IsChecked(Setting(*Graph, Key) == TEXT("1") ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
			         .OnCheckStateChanged_Lambda(
			             [Target, Key](ECheckBoxState State)
			             { SetSetting(Target.Get(), Key, State == ECheckBoxState::Checked ? TEXT("1") : TEXT("")); })];
		};
		Option(PublishedKey, LOCTEXT("Publish", "Publish as Service"));
		Option(AsyncKey, LOCTEXT("Async", "Asynchronous"));
		const auto Label = LOCTEXT("Name", "Service Name");
		Section.AddCustomRow(Label)
		    .NameContent()[SNew(STextBlock).Text(Label)]
		    .ValueContent()[SNew(SEditableTextBox)
		                        .HintText(FText::FromString(Blueprint->GetName()))
		                        .Text(FText::FromString(Setting(*Graph, NameKey)))
		                        .OnTextCommitted_Lambda(
		                            [Target](const FText& Value, ETextCommit::Type)
		                            { SetSetting(Target.Get(), NameKey, Value.ToString().TrimStartAndEnd()); })];
		FAuthorServices Services;
		FString Error;
		Services.Discover(Error);
		Options.Add(MakeShared<FString>());
		TSharedPtr<FString> Selected = Options[0];
		Services.Imports.Append(Services.GameInterfaces);
		for (const auto& Pair : Services.Imports)
		{
			auto Name = MakeShared<FString>(Pair.Key);
			Options.Add(Name);
			if (Setting(*Graph, InterfaceKey) == Pair.Key)
			{
				Selected = Name;
			}
		}
		const auto Implements = LOCTEXT("Implements", "Implements");
		Section.AddCustomRow(Implements)
		    .NameContent()[SNew(STextBlock).Text(Implements)]
		    .ValueContent()[SNew(STextComboBox)
		                        .OptionsSource(&Options)
		                        .InitiallySelectedItem(Selected)
		                        .OnGetTextLabelForItem_Lambda(
		                            [](TSharedPtr<FString> Choice) {
			                            return Choice && !Choice->IsEmpty()
			                                       ? *Choice
			                                       : LOCTEXT("New", "New Interface").ToString();
		                            })
		                        .OnSelectionChanged_Lambda(
		                            [Target](TSharedPtr<FString> Choice, ESelectInfo::Type)
		                            {
			                            if (Choice)
			                            {
				                            SetSetting(Target.Get(), InterfaceKey, *Choice);
			                            }
		                            })];
	}

private:
	TArray<TSharedPtr<FString>> Options;
};
} // namespace

static void RefreshServiceHeaders()
{
	FAuthorServices Catalog;
	FString Error;
	if (!Catalog.Discover(Error) ||
	    !WriteServiceHeaders(Catalog, FPaths::ProjectIntermediateDir() / TEXT("ModTools/Include"), Error))
	{
		UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
	}
}

void RegisterServiceEditor()
{
	RefreshServiceHeaders();
	auto& Kismet = FModuleManager::LoadModuleChecked<FBlueprintEditorModule>(TEXT("Kismet"));
	DetailsHandle = Kismet.RegisterFunctionCustomization(
	    UK2Node_FunctionEntry::StaticClass(), FOnGetFunctionCustomizationInstance::CreateLambda(
	                                              [](TSharedPtr<IBlueprintEditor>) -> TSharedPtr<IDetailCustomization>
	                                              { return MakeShared<FServiceDetails>(); }));
	WatchedDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Services"));
	IFileManager::Get().MakeDirectory(*WatchedDirectory, true);
	auto* Watcher = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).Get();
	if (Watcher)
	{
		Watcher->RegisterDirectoryChangedCallback_Handle(WatchedDirectory,
		                                                 IDirectoryWatcher::FDirectoryChanged::CreateLambda(
		                                                     [](const TArray<FFileChangeData>&)
		                                                     {
			                                                     RefreshServiceHeaders();
			                                                     if (auto* Actions = FBlueprintActionDatabase::TryGet())
			                                                     {
				                                                     Actions->RefreshClassActions(
				                                                         UModServiceNode::StaticClass());
			                                                     }
		                                                     }),
		                                                 WatchHandle);
	}
}

void UnregisterServiceEditor()
{
	if (auto* Kismet = FModuleManager::GetModulePtr<FBlueprintEditorModule>(TEXT("Kismet"));
	    Kismet && DetailsHandle.IsValid())
	{
		Kismet->UnregisterFunctionCustomization(UK2Node_FunctionEntry::StaticClass(), DetailsHandle);
	}
	if (auto* Watch = FModuleManager::GetModulePtr<FDirectoryWatcherModule>(TEXT("DirectoryWatcher"));
	    Watch && Watch->Get() && WatchHandle.IsValid())
	{
		Watch->Get()->UnregisterDirectoryChangedCallback_Handle(WatchedDirectory, WatchHandle);
	}
}

bool CollectBlueprintServices(const UBlueprint& Blueprint, const FString& ClassId, bool bGameInstance,
                              FAuthorServices& Services, FString& Error)
{
	TArray<UEdGraph*> Graphs;
	Blueprint.GetAllGraphs(Graphs);
	for (auto* Graph : Graphs)
	{
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			const auto* Call = Cast<UModServiceNode>(Node);
			if (!Call || !Call->GetExecPin() || Call->GetExecPin()->LinkedTo.IsEmpty())
			{
				continue;
			}
			const auto* Source = Services.Imports.Find(Call->Service);
			const auto* Method = Source ? Source->Contract.FindMethod(Call->Method) : nullptr;
			const bool bMatching =
			    Call->Method.IsEmpty()
			        ? Source && !Call->bAsync && Call->Signature == Source->Contract.Signature
			        : Method && Call->Signature == Method->Signature && Call->bAsync == Method->bAsync;
			if (!bMatching)
			{
				Error = TEXT("Missing or changed .modservice declaration: ") + Call->Service + TEXT(".") + Call->Method;
				return false;
			}
			Services.Used.Add(Call->Service);
		}
	}
	TMap<FString, FServiceExport> Bindings;
	TMap<FString, FString> Interfaces;
	for (const UEdGraph* Graph : Blueprint.FunctionGraphs)
	{
		if (!Graph || Setting(*Graph, PublishedKey) != TEXT("1"))
		{
			continue;
		}
		const FString Override = Setting(*Graph, NameKey);
		const FString Name = Override.IsEmpty() ? Blueprint.GetName() : Override;
		const FString Implements = Setting(*Graph, InterfaceKey);
		const auto* Imported = Services.FindInterface(Implements);
		FString Namespace = Services.ModId, Local;
		if (Imported)
		{
			Imported->Contract.TypeId.Split(TEXT("."), &Namespace, &Local);
		}
		auto& Binding = Bindings.FindOrAdd(Name);
		Binding.ClassId = ClassId;
		Binding.Contract.Name = Name;
		Binding.Contract.bGameInstance = bGameInstance;
		auto& Method = Binding.Contract.Methods.AddDefaulted_GetRef();
		Method.bAsync = Setting(*Graph, AsyncKey) == TEXT("1");
		const UFunction* Function =
		    Blueprint.GeneratedClass->FindFunctionByName(Graph->GetFName(), EIncludeSuperFlag::ExcludeSuper);
		const auto ViewId = [](const UClass* Class)
		{ return Class ? Class->GetMetaData(TEXT("ModParentTypeId")) : FString(); };
		if (Interfaces.FindOrAdd(Name, Implements) != Implements || !Function ||
		    !Env::Reflection::DescribeFunction(*Function, Namespace, Binding.Contract, Method, ViewId))
		{
			Error = TEXT("Unsupported Blueprint service signature or conflicting interface: ") + Graph->GetPathName();
			return false;
		}
	}
	Bindings.KeySort([](const FString& A, const FString& B) { return A < B; });
	for (auto& Pair : Bindings)
	{
		if (!Services.Publish(MoveTemp(Pair.Value), Interfaces.FindChecked(Pair.Key), Error))
		{
			return false;
		}
	}
	return true;
}
} // namespace Mod::Editor

#undef LOCTEXT_NAMESPACE
