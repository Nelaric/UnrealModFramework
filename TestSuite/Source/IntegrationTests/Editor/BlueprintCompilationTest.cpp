// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "ModTestWorld.h"
#include "UObject/UnrealType.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIntegrationBlueprintCompilationTest,
                                 "Nelaric.TestSuite.Runtime.IntegrationTests.Editor.Blueprint.BlueprintCompilation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIntegrationBlueprintCompilationTest::RunTest(const FString&)
{
	const FName Name = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("BP_TestSuite"));
	UBlueprint* Blueprint =
	    FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), GetTransientPackage(), Name, BPTYPE_Normal);
	if (!TestNotNull(TEXT("Create an ephemeral Actor Blueprint"), Blueprint))
	{
		return false;
	}
	TStrongObjectPtr<UBlueprint> BlueprintOwner(Blueprint);
	const FName Member = TEXT("ReadTestValue");
	UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, Member, UEdGraph::StaticClass(),
	                                                        UEdGraphSchema_K2::StaticClass());
	FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Graph, true, nullptr);
	TArray<UK2Node_FunctionEntry*> Entries;
	Graph->GetNodesOfClass(Entries);
	if (!TestEqual(TEXT("Exactly one entry node"), Entries.Num(), 1))
	{
		return false;
	}
	UK2Node_FunctionResult* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entries[0]);
	FEdGraphPinType PinType;
	PinType.PinCategory = UEdGraphSchema_K2::PC_Int;
	auto* Input = Entries[0]->CreateUserDefinedPin(TEXT("Input"), PinType, EGPD_Output);
	auto* Output = Result->CreateUserDefinedPin(UEdGraphSchema_K2::PN_ReturnValue, PinType, EGPD_Input);
	if (!TestNotNull(TEXT("Create an integer input"), Input) || !TestNotNull(TEXT("Create an integer output"), Output))
	{
		return false;
	}
	Input->MakeLinkTo(Output);
	auto* EntryExec = Entries[0]->FindPinChecked(UEdGraphSchema_K2::PN_Then);
	auto* ExitExec = Result->FindPinChecked(UEdGraphSchema_K2::PN_Execute);
	if (!EntryExec->LinkedTo.Contains(ExitExec))
	{
		EntryExec->MakeLinkTo(ExitExec);
	}
	FCompilerResultsLog Log;
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave, &Log);
	if (!TestEqual(TEXT("Kismet compilation errors"), Log.NumErrors, 0) ||
	    !TestNotNull(TEXT("Generated Blueprint class"), Blueprint->GeneratedClass.Get()))
	{
		return false;
	}
	FTestWorld World(true);
	World.Get().InitializeActorsForPlay(FURL());
	auto* Actor = World.Get().SpawnActor<AActor>(Blueprint->GeneratedClass);
	if (!TestNotNull(TEXT("Construct the compiled gameplay instance"), Actor))
	{
		return false;
	}
	UFunction* Function = Actor->FindFunction(Member);
	if (!TestNotNull(TEXT("Generated member is discoverable"), Function))
	{
		return false;
	}
	const auto* Return = CastField<FIntProperty>(Function->GetReturnProperty());
	const auto* Argument = FindFProperty<FIntProperty>(Function, TEXT("Input"));
	if (!TestNotNull(TEXT("Kismet generated the integer result contract"), Return) ||
	    !TestNotNull(TEXT("Kismet generated the integer argument"), Argument))
	{
		return false;
	}
	TArray<uint8> Params;
	Params.SetNumZeroed(Function->ParmsSize);
	for (const int32 Value : {37, -11})
	{
		Argument->SetPropertyValue_InContainer(Params.GetData(), Value);
		Actor->ProcessEvent(Function, Params.GetData());
		if (!TestEqual(TEXT("Compiled Blueprint bytecode copies the argument to the result"),
		               Return->GetPropertyValue_InContainer(Params.GetData()), Value))
		{
			return false;
		}
	}
	return true;
}

} // namespace Mod::Tests

#endif
