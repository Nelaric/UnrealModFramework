// Copyright (c) 2026 Nelaric Contributors
// The Blueprint graph sees typed pins. Only compiled ModEnv calls remain in the cooked graph.
#include "ModServiceNode.h"

#include "BlueprintActionDatabaseRegistrar.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraphNodeUtils.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "K2Node_IfThenElse.h"
#include "KismetCompiler.h"
#include "ModServiceLibrary.h"
#include "Packaging/ModAuthorServices.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "ModServiceNode"

namespace
{
using FSchema = UEdGraphSchema_K2;
struct FServicePin
{
	FName Name;
	FString Wire;
	FEdGraphPinType Type;
};

bool AddServicePin(const Mod::Env::FServiceDesc& Service, const FString& Name, const FString& Type,
                   TArray<FServicePin>& Pins)
{
	const auto* Declared = Service.FindType(Type);
	if (Declared && !Declared->Fields.IsEmpty())
	{
		for (const auto& Field : Declared->Fields)
		{
			if (!AddServicePin(Service, Name + TEXT(".") + Field.Name, Field.Type, Pins))
			{
				return false;
			}
		}
		return true;
	}
	if (Pins.Num() >= 512 || Name.Len() >= NAME_SIZE)
	{
		return false;
	}
	auto& Item = Pins.AddDefaulted_GetRef();
	Item.Name = FName(*Name);
	Item.Wire = Declared ? TEXT("int64") : Type;
	if (Item.Wire == TEXT("string"))
		Item.Type.PinCategory = FSchema::PC_String;
	else if (Item.Wire == TEXT("bool"))
		Item.Type.PinCategory = FSchema::PC_Boolean;
	else if (Item.Wire == TEXT("uint8"))
		Item.Type.PinCategory = FSchema::PC_Byte;
	else if (Item.Wire == TEXT("float") || Item.Wire == TEXT("double"))
	{
		Item.Type.PinCategory = FSchema::PC_Real;
		Item.Type.PinSubCategory = Item.Wire == TEXT("float") ? FSchema::PC_Float : FSchema::PC_Double;
	}
	else if (Item.Wire.StartsWith(TEXT("object:")))
	{
		Item.Type.PinCategory = FSchema::PC_Object;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (It->GetOutermost()->GetFName() == TEXT("/Script/GameExport") &&
			    It->GetMetaData(TEXT("ModParentTypeId")) == Type.RightChop(7))
			{
				Item.Type.PinSubCategoryObject = *It;
				return true;
			}
		}
		return false;
	}
	else
	{
		Item.Type.PinCategory =
		    Item.Wire.EndsWith(TEXT("64")) || Item.Wire == TEXT("uint32") ? FSchema::PC_Int64 : FSchema::PC_Int;
	}
	return true;
}

bool ResolvePins(const UModServiceNode& Node, TArray<FServicePin>& Input, TArray<FServicePin>& Output)
{
	Mod::Editor::FAuthorServices Catalog;
	FString Error;
	if (!Catalog.Discover(Error))
	{
		return false;
	}
	const auto* Found = Catalog.Imports.Find(Node.Service);
	if (Node.Method.IsEmpty())
	{
		return Found && !Node.bAsync && Node.Signature == Found->Contract.Signature;
	}
	const auto* Method = Found ? Found->Contract.FindMethod(Node.Method) : nullptr;
	if (!Method || Method->Signature != Node.Signature || Method->bAsync != Node.bAsync)
	{
		return false;
	}
	for (const auto& Field : Method->Inputs)
	{
		if (!AddServicePin(Found->Contract, TEXT("In.") + Field.Name, Field.Type, Input))
		{
			return false;
		}
	}
	return Method->Result == TEXT("void") || AddServicePin(Found->Contract, TEXT("Result"), Method->Result, Output);
}
} // namespace

UModAsyncServiceNode::UModAsyncServiceNode(const FObjectInitializer& Initializer) : Super(Initializer)
{
	ProxyFactoryClass = UModServiceRequest::StaticClass();
	ProxyClass = UModServiceRequest::StaticClass();
	ProxyFactoryFunctionName = GET_FUNCTION_NAME_CHECKED(UModServiceRequest, BeginService);
	ProxyActivateFunctionName = GET_FUNCTION_NAME_CHECKED(UModServiceRequest, Activate);
}

FText UModServiceNode::GetNodeTitle(ENodeTitleType::Type) const
{
	if (!Method.IsEmpty())
	{
		return FText::AsCultureInvariant(Service + TEXT(".") + Method);
	}
	FNodeTextCache Title;
	Title.SetCachedText(FText::Format(LOCTEXT("Acquire", "Acquire {0}"), FText::AsCultureInvariant(Service)), this);
	return Title.GetCachedText();
}

FText UModServiceNode::GetMenuCategory() const
{
	return FText::Format(LOCTEXT("Category", "Mod|Service|{0}"), FText::AsCultureInvariant(Service));
}

FBlueprintNodeSignature UModServiceNode::GetSignature() const
{
	auto Identity = Super::GetSignature();
	Identity.AddNamedValue(TEXT("Service"), Service);
	Identity.AddNamedValue(TEXT("Method"), Method);
	Identity.AddNamedValue(TEXT("Signature"), Signature);
	return Identity;
}

bool UModServiceNode::IsCompatibleWithGraph(const UEdGraph* TargetGraph) const
{
	return Super::IsCompatibleWithGraph(TargetGraph) &&
	       (!bAsync || TargetGraph->GetSchema()->GetGraphType(TargetGraph) == GT_Ubergraph);
}

void UModServiceNode::GetMenuActions(FBlueprintActionDatabaseRegistrar& Registrar) const
{
	if (!Registrar.IsOpenForRegistration(GetClass()))
	{
		return;
	}
	Mod::Editor::FAuthorServices Catalog;
	FString Error;
	if (!Catalog.Discover(Error))
	{
		UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
		return;
	}
	for (const auto& Pair : Catalog.Imports)
	{
		const auto Add = [&](const FString& LocalMethod, const FString& Hash, bool bDeferred)
		{
			auto* Spawner = UBlueprintNodeSpawner::Create(GetClass());
			Spawner->CustomizeNodeDelegate = UBlueprintNodeSpawner::FCustomizeNodeDelegate::CreateLambda(
			    [Id = Pair.Key, LocalMethod, Hash, bDeferred](UEdGraphNode* Node, bool)
			    {
				    auto* Call = CastChecked<UModServiceNode>(Node);
				    Call->Service = Id;
				    Call->Method = LocalMethod;
				    Call->Signature = Hash;
				    Call->bAsync = bDeferred;
			    });
			Registrar.AddBlueprintAction(GetClass(), Spawner);
		};
		Add({}, Pair.Value.Contract.Signature, false);
		for (const auto& Entry : Pair.Value.Contract.Methods)
		{
			Add(Entry.Name, Entry.Signature, Entry.bAsync);
		}
	}
}

void UModServiceNode::AllocateDefaultPins()
{
	CreatePin(EGPD_Input, FSchema::PC_Exec, FSchema::PN_Execute);
	CreatePin(EGPD_Output, FSchema::PC_Exec, TEXT("Completed"))->PinFriendlyName = LOCTEXT("Completed", "Completed");
	CreatePin(EGPD_Output, FSchema::PC_Exec, TEXT("Failed"))->PinFriendlyName = LOCTEXT("Failed", "Failed");
	CreatePin(Method.IsEmpty() ? EGPD_Output : EGPD_Input, FSchema::PC_Struct, FModServiceHandle::StaticStruct(),
	          TEXT("Handle"))
	    ->PinFriendlyName = LOCTEXT("Handle", "Handle");
	if (Method.IsEmpty())
	{
		return;
	}
	if (bAsync)
	{
		CreatePin(EGPD_Output, FSchema::PC_Exec, FSchema::PN_Then);
		CreatePin(EGPD_Output, FSchema::PC_Object, UModServiceRequest::StaticClass(), TEXT("Request"))
		    ->PinFriendlyName = LOCTEXT("Request", "Request");
	}
	TArray<FServicePin> Input, Output;
	if (ResolvePins(*this, Input, Output))
	{
		for (const auto& Pin : Input)
		{
			auto* Value = CreatePin(EGPD_Input, Pin.Type, Pin.Name);
			GetDefault<FSchema>()->SetPinAutogeneratedDefaultValueBasedOnType(Value);
		}
		for (const auto& Pin : Output)
		{
			auto* Result = CreatePin(EGPD_Output, Pin.Type, Pin.Name);
			if (Pin.Name == TEXT("Result"))
			{
				Result->PinFriendlyName = LOCTEXT("Result", "Result");
			}
		}
	}
}

void UModServiceNode::ExpandNode(FKismetCompilerContext& Compiler, UEdGraph* Graph)
{
	Super::ExpandNode(Compiler, Graph);
	TArray<FServicePin> Input, Output;
	if (!ResolvePins(*this, Input, Output))
	{
		Compiler.MessageLog.Error(
		    *LOCTEXT("SignatureChanged", "@@ requires its original .modservice method signature.").ToString(), this);
		BreakAllNodeLinks();
		return;
	}
	const auto Function = [&](FName Entry)
	{
		auto* Node = Compiler.SpawnIntermediateNode<UK2Node_CallFunction>(this, Graph);
		Node->FunctionReference.SetExternalMember(Entry, UModServiceLibrary::StaticClass());
		Node->AllocateDefaultPins();
		return Node;
	};
	auto* Handle = FindPin(TEXT("Handle"));
	if (!Handle)
	{
		Compiler.MessageLog.Error(*LOCTEXT("RefreshHandle", "Refresh the service handle pin on @@.").ToString(), this);
		BreakAllNodeLinks();
		return;
	}
	const auto ConnectOutcome = [&](UK2Node_CallFunction* Call)
	{
		auto* Branch = Compiler.SpawnIntermediateNode<UK2Node_IfThenElse>(this, Graph);
		Branch->AllocateDefaultPins();
		Call->GetThenPin()->MakeLinkTo(Branch->GetExecPin());
		Call->GetReturnValuePin()->MakeLinkTo(Branch->GetConditionPin());
		Compiler.MovePinLinksToIntermediate(*FindPinChecked(TEXT("Completed")), *Branch->GetThenPin());
		Compiler.MovePinLinksToIntermediate(*FindPinChecked(TEXT("Failed")), *Branch->GetElsePin());
	};
	if (Method.IsEmpty())
	{
		auto* Lookup = Function(GET_FUNCTION_NAME_CHECKED(UModServiceLibrary, ResolveService));
		Lookup->FindPinChecked(TEXT("Service"))->DefaultValue = Service;
		Lookup->FindPinChecked(TEXT("Signature"))->DefaultValue = Signature;
		Compiler.MovePinLinksToIntermediate(*GetExecPin(), *Lookup->GetExecPin());
		Compiler.MovePinLinksToIntermediate(*Handle, *Lookup->FindPinChecked(TEXT("Handle")));
		ConnectOutcome(Lookup);
		BreakAllNodeLinks();
		return;
	}
	auto* Begin = Function(GET_FUNCTION_NAME_CHECKED(UModServiceLibrary, BeginArguments));
	if (!Handle->LinkedTo.IsEmpty())
	{
		Begin->FindPinChecked(TEXT("bBound"))->DefaultValue = TEXT("true");
		Compiler.MovePinLinksToIntermediate(*Handle, *Begin->FindPinChecked(TEXT("Handle")));
	}
	auto* Arguments = Begin->GetReturnValuePin();
	for (const auto& Field : Input)
	{
		auto* Pin = FindPin(Field.Name);
		if (!Pin || Pin->PinType != Field.Type)
		{
			Compiler.MessageLog.Error(*LOCTEXT("RefreshInputs", "Refresh the input pins on @@.").ToString(), this);
			BreakAllNodeLinks();
			return;
		}
		auto* Append = Function(GET_FUNCTION_NAME_CHECKED(UModServiceLibrary, AppendValue));
		Arguments->MakeLinkTo(Append->FindPinChecked(TEXT("Arguments")));
		Append->FindPinChecked(TEXT("Type"))->DefaultValue = Field.Wire;
		auto* Value = Append->FindPinChecked(TEXT("V"));
		Value->PinType = Field.Type;
		Compiler.MovePinLinksToIntermediate(*Pin, *Value);
		Arguments = Append->GetReturnValuePin();
	}
	UK2Node* Invoke = nullptr;
	if (bAsync)
	{
		Invoke = Compiler.SpawnIntermediateNode<UModAsyncServiceNode>(this, Graph);
		Invoke->AllocateDefaultPins();
		Compiler.MovePinLinksToIntermediate(*FindPinChecked(TEXT("Request")),
		                                    *Invoke->FindPinChecked(TEXT("AsyncTaskProxy")));
		Compiler.MovePinLinksToIntermediate(*FindPinChecked(FSchema::PN_Then),
		                                    *Invoke->FindPinChecked(FSchema::PN_Then));
		Compiler.MovePinLinksToIntermediate(*FindPinChecked(TEXT("Completed")),
		                                    *Invoke->FindPinChecked(TEXT("Completed")));
		Compiler.MovePinLinksToIntermediate(*FindPinChecked(TEXT("Failed")), *Invoke->FindPinChecked(TEXT("Failed")));
	}
	else
	{
		auto* Call = Function(GET_FUNCTION_NAME_CHECKED(UModServiceLibrary, InvokeService));
		Invoke = Call;
		ConnectOutcome(Call);
	}
	Compiler.MovePinLinksToIntermediate(*GetExecPin(), *Invoke->GetExecPin());
	Invoke->FindPinChecked(TEXT("Service"))->DefaultValue = Service;
	Invoke->FindPinChecked(TEXT("Method"))->DefaultValue = Method;
	Invoke->FindPinChecked(TEXT("Signature"))->DefaultValue = Signature;
	Arguments->MakeLinkTo(Invoke->FindPinChecked(TEXT("Arguments")));
	TArray<FString> Names;
	for (const auto& Field : Output)
	{
		Names.Add(Field.Wire);
	}
	const FString Layout = FString::Join(Names, TEXT("|"));
	for (int32 Index = 0; Index < Output.Num(); ++Index)
	{
		const auto& Field = Output[Index];
		auto* Pin = FindPin(Field.Name);
		if (!Pin || Pin->PinType != Field.Type)
		{
			Compiler.MessageLog.Error(*LOCTEXT("RefreshResults", "Refresh the result pins on @@.").ToString(), this);
			break;
		}
		auto* Read = Function(GET_FUNCTION_NAME_CHECKED(UModServiceLibrary, ReadValue));
		Invoke->FindPinChecked(TEXT("Payload"))->MakeLinkTo(Read->FindPinChecked(TEXT("Payload")));
		Read->FindPinChecked(TEXT("Layout"))->DefaultValue = Layout;
		Read->FindPinChecked(TEXT("Index"))->DefaultValue = FString::FromInt(Index);
		auto* Value = Read->FindPinChecked(TEXT("V"));
		Value->PinType = Field.Type;
		Compiler.MovePinLinksToIntermediate(*Pin, *Value);
	}
	BreakAllNodeLinks();
}

#undef LOCTEXT_NAMESPACE
