// Copyright (c) 2026 Nelaric Contributors
#include "ZeroConfigBlueprintFixture.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_ModExtensionPoint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "ModBlueprintExports.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace
{
UK2Node_FunctionEntry* FindEntry(UEdGraph& Graph)
{
	TArray<UK2Node_FunctionEntry*> Entries;
	Graph.GetNodesOfClass(Entries);
	return Entries.Num() == 1 ? Entries[0] : nullptr;
}

UK2Node_ModExtensionPoint& AddPoint(UEdGraph& Graph, const UModBlueprintExportEntry& Declaration, int32 X, bool bHook)
{
	FGraphNodeCreator<UK2Node_ModExtensionPoint> Creator(Graph);
	auto* Point = Creator.CreateNode();
	Point->Declaration = Declaration.EntryGuid;
	Point->NodePosX = X;
	Point->bHook = bHook;
	Creator.Finalize();
	return *Point;
}
} // namespace

UZeroConfigBlueprintFixtureCommandlet::UZeroConfigBlueprintFixtureCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UZeroConfigBlueprintFixtureCommandlet::Main(const FString&)
{
	const TCHAR* PackageName = TEXT("/Game/Blueprints/BP_ZeroConfigExports");
	UPackage* Package = CreatePackage(PackageName);
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package,
	                                                                TEXT("BP_ZeroConfigExports"), BPTYPE_Normal);
	if (!Blueprint)
	{
		UE_LOG(LogTemp, Error, TEXT("Could not create the Blueprint fixture."));
		return 1;
	}
	auto* Exports = UModBlueprintExports::FindOrAdd(Blueprint);
	FText Error;
	auto* API = Exports->AddAPI(Blueprint, TEXT("RunExtensions"), Error);
	auto* Hook = Exports->AddHook(Blueprint, TEXT("AdjustValue"), Error);
	auto* Event = Exports->AddEvent(Blueprint, TEXT("ValueUpdated"), Error);
	if (!API || !Hook || !Event)
	{
		UE_LOG(LogTemp, Error, TEXT("Could not create the Blueprint fixture declarations: %s"), *Error.ToString());
		return 1;
	}
	if (API->Scope != TEXT("World") || API->FailureRule != TEXT("ReturnError") ||
	    Event->PublishRule != TEXT("Immediate") || !Event->bAuthorityOnly)
	{
		UE_LOG(LogTemp, Error, TEXT("The Blueprint fixture did not receive the default export metadata."));
		return 1;
	}
	Event->bScalarPayload = true;
	auto* HookEntry = FindEntry(*Hook->OriginalGraph);
	auto* APIEntry = FindEntry(*API->ImplementationGraph);
	if (!HookEntry || !APIEntry)
	{
		UE_LOG(LogTemp, Error, TEXT("The Blueprint fixture has a missing function entry."));
		return 1;
	}
	auto* HookReturn = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(HookEntry);
	const FEdGraphPinType Scalar(UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Float, nullptr,
	                             EPinContainerType::None, false, FEdGraphTerminalType());
	auto* Input = HookEntry->CreateUserDefinedPin(TEXT("Value"), Scalar, EGPD_Output);
	auto* Output = HookReturn->CreateUserDefinedPin(TEXT("Result"), Scalar, EGPD_Input);
	Input->MakeLinkTo(Output);

	auto& HookPoint = AddPoint(*API->ImplementationGraph, *Hook, 300, true);
	auto& EventPoint = AddPoint(*API->ImplementationGraph, *Event, 600, false);
	APIEntry->FindPinChecked(UEdGraphSchema_K2::PN_Then)
	    ->MakeLinkTo(HookPoint.FindPinChecked(UEdGraphSchema_K2::PN_Execute));
	HookPoint.FindPinChecked(UEdGraphSchema_K2::PN_Then)
	    ->MakeLinkTo(EventPoint.FindPinChecked(UEdGraphSchema_K2::PN_Execute));
	HookPoint.FindPinChecked(TEXT("Result"))->MakeLinkTo(EventPoint.FindPinChecked(TEXT("Value")));

	FCompilerResultsLog Results;
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave, &Results);
	if (Results.NumErrors != 0)
	{
		UE_LOG(LogTemp, Error, TEXT("The Blueprint fixture has %d compiler errors."), Results.NumErrors);
		return 1;
	}
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	return UPackage::SavePackage(Package, Blueprint, *File, Args) ? 0 : 1;
}
