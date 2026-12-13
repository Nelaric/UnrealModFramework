// Copyright (c) 2026 Nelaric Contributors
#include "BlueprintBehaviorWriter.h"

#include "Common/Hash/Hash.h"
#include "Common/ValueLayout.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"

#include "SDK/Generation/BehaviorStages.h"
#include "SDK/Generation/CppLiteral.h"
#include "SDK/Generation/GeneratedFile.h"

#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace Mod::SDKTool
{
namespace
{
struct FBehavior
{
	std::string TypeId;
	std::string View;
	std::string ViewSignature;
	std::string Base = "UObject";
	std::string PublicHeader;
	std::string WorldSignature;
	bool bPlayerProvider = false;
	bool bPayload = false;
	std::vector<Json> APIs;
	std::vector<const Json*> Channels;
};

// Hook-only classes need not occur in the API object projection. Use the
// published owner of the channel, never the display name of a generated class.
std::string PublishedOwner(const Json& Contract, const Json& Channel)
{
	if (Channel.contains("sourceTypeId"))
	{
		return JsonDocument::Text(Channel, "sourceTypeId");
	}
	const auto Wire = Contract.find("wasm");
	if (Wire != Contract.end() && Wire->contains("extensionOwners"))
	{
		return Wire->at("extensionOwners").value(JsonDocument::Text(Channel, "id"), "");
	}
	return {};
}

// The editor and the cooked host compile the same table. UHT metadata alone
// is insufficient because cooked builds can strip it.
void WriteBlueprintCatalog(const std::filesystem::path& Module, const std::string& APIMacro,
                           const std::string& Aggregate, const std::map<std::string, FBehavior>& Classes,
                           bool bGameHost)
{
	std::ostringstream Header, Source;
	Header << R"(// Copyright (c) 2026 Nelaric Contributors
/** @file GameExportBlueprintSDK.h
 * @brief Game Thread queries into this release's native SDK parent table.
 */
#pragma once

#include "CoreMinimal.h"

/// Published Blueprint parents and reflected overrides for author packaging.
namespace Mod::SDK
{
/// Receives the operation, signature, phase and Execute entry synchronously.
using FBlueprintCallbackVisitor = TFunctionRef<void(const TCHAR*, const TCHAR*, const TCHAR*, const TCHAR*)>;
/// Returns true only for a published direct extension parent. Null is rejected.
)" << APIMacro
	       << R"( bool IsBlueprintParent(const UClass* Parent);
/** @brief Describes one concrete Blueprint class. No callback is emitted on failure.
 * @details Returns false with empty outputs for an unpublished parent. Copy
 * callback strings if retained. The caller owns the class for this call.
 */
)" << APIMacro
	       << R"( bool DescribeBlueprintClass(const UClass* Implementation, FString& ParentTypeId,
                                            FString& Scope, FBlueprintCallbackVisitor Callback);
} // namespace Mod::SDK
)";
	Source << "// Copyright (c) 2026 Nelaric Contributors\n#include \"GameExportBlueprintSDK.h\"\n"
	       << "#include \"ModInstance.h\"\n#include \"Engine/BlueprintGeneratedClass.h\"\n"
	       << "#include " << CppLiteral::Literal(Aggregate) << "\n";
	if (bGameHost)
	{
		Source << "#include \"ModBPHost.h\"\n";
	}
	Source << R"(
namespace Mod::SDK
{
namespace
{
void VisitParents(TFunctionRef<void(UClass*, const TCHAR*)> Visit)
{
	Visit(UModInstance::StaticClass(), TEXT("/Script/ModLoader.ModInstance"));
)";
	std::set<std::string> Parents;
	for (const auto& [NativeName, Behavior] : Classes)
	{
		if (Behavior.TypeId.empty() || Behavior.bPlayerProvider)
		{
			continue;
		}
		if (!Parents.insert(Behavior.TypeId).second)
		{
			throw std::runtime_error("Duplicate published Blueprint parent ID: " + Behavior.TypeId);
		}
		Source << "\tVisit(" << EditorBehaviorClassName(Behavior.PublicHeader) << "::StaticClass(), TEXT("
		       << CppLiteral::Literal(Behavior.TypeId) << "));\n";
	}
	Source << R"(}
} // namespace

bool IsBlueprintParent(const UClass* Parent)
{
	if (!IsInGameThread() || !IsValid(Parent)) { return false; }
	bool bFound = false;
	VisitParents([&](UClass* Type, const TCHAR*) { bFound |= Type == Parent; });
	return bFound;
}

bool DescribeBlueprintClass(const UClass* Implementation, FString& ParentTypeId, FString& Scope,
                            FBlueprintCallbackVisitor Callback)
{
	ParentTypeId.Reset();
	Scope.Reset();
	if (!IsInGameThread() || !IsValid(Implementation) || !Implementation->IsA<UBlueprintGeneratedClass>() ||
	    Implementation->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_Native))
	{
		return false;
	}
	const UClass* Parent = Implementation->GetSuperClass();
	VisitParents([&](UClass* Type, const TCHAR* Id)
	{
		if (Type == Parent) { ParentTypeId = Id; }
	});
	if (ParentTypeId.IsEmpty()) { return false; }
	const auto Add = [&](const TCHAR* Operation, const TCHAR* Signature, const TCHAR* Stage, const TCHAR* Entry)
	{
		if (Implementation->IsFunctionImplementedInScript(FName(Entry)))
		{
			Callback(Operation, Signature, Stage, Entry);
		}
	};
	if (Parent == UModInstance::StaticClass())
	{
		Scope = TEXT("GameInstance");
)";
	for (const auto* Method :
	     {"OnModLoadCompleted", "OnModBeforeUnload", "OnModRegister", "OnModBind", "OnModWorldClosing"})
	{
		Source << "\t\tAdd(TEXT(\"" << Method << "\"), TEXT(\"umf.lifecycle.v1\"), TEXT(\"Lifecycle\"), TEXT(\"Execute"
		       << Method << "\"));\n";
	}
	Source << "\t\treturn true;\n\t}\n\tScope = TEXT(\"World\");\n";
	for (const auto& [NativeName, Behavior] : Classes)
	{
		if (Behavior.Channels.empty())
		{
			continue;
		}
		// Only traverse SDK ancestry after checking the implementation's exact direct parent.
		Source << "\tif (Parent->IsChildOf(" << EditorBehaviorClassName(Behavior.PublicHeader)
		       << "::StaticClass()))\n\t{\n";
		for (const auto* Channel : Behavior.Channels)
		{
			for (const auto& [Method, Stage] : BehaviorStages(*Channel))
			{
				Source << "\t\tAdd(TEXT(" << CppLiteral::Literal(JsonDocument::Text(*Channel, "id")) << "), TEXT("
				       << CppLiteral::Literal(JsonDocument::Text(*Channel, "signatureHash")) << "), TEXT("
				       << CppLiteral::Literal(Stage) << "), TEXT(" << CppLiteral::Literal("Execute" + Method)
				       << "));\n";
			}
		}
		Source << "\t}\n";
	}
	Source << "\treturn true;\n}\n";
	if (bGameHost)
	{
		Source << "\nstatic BP::FSDKRegistration PublishedParents(&VisitParents, &DescribeBlueprintClass);\n";
	}
	Source << "} // namespace Mod::SDK\n";
	GeneratedFile::WriteSource(Module / "Public" / "GameExportBlueprintSDK.h", Header.str());
	GeneratedFile::WriteSource(Module / "Private" / "GameExportBlueprintSDK.cpp", Source.str());
}

Json AsTypedMethod(const Json& API)
{
	if (API.at("shape") == "TypedMethod")
	{
		return API;
	}
	Json Method = API;
	Method["blueprint"] = true;
	Method["parameters"] = Json::array();
	if (API.at("shape") == "ObjectGetter")
	{
		Method["result"] = {{"kind", "ObjectReference"}, {"typeId", API.at("resultTypeId")}};
	}
	else
	{
		Method["parameters"].push_back({{"kind", "Scalar"}, {"cppType", "float"}});
		Method["result"] = {{"kind", "Scalar"}, {"cppType", "float"}};
	}
	return Method;
}

// The top-level signature describes the native cdecl adapter. Blueprint and
// WASM both invoke the published projection through the same host dispatch.
const Json& PublishedAPIBinding(const Json& API)
{
	const auto Id = JsonDocument::Text(API, "id");
	const auto Binding = API.find("wasm");
	if (Binding == API.end() || !Binding->is_object())
	{
		throw std::runtime_error("Missing or invalid wasm binding for Blueprint API " + Id);
	}
	if (!Binding->contains("operationId") || Binding->at("operationId") != Id)
	{
		throw std::runtime_error("Missing or mismatched wasm.operationId for Blueprint API " + Id);
	}
	if (!Binding->contains("scope") || Binding->at("scope") != API.at("scope") || !Binding->contains("stage") ||
	    Binding->at("stage") != "API")
	{
		throw std::runtime_error("Missing or mismatched wasm.scope or wasm.stage for Blueprint API " + Id);
	}
	const auto Signature = Binding->find("signature");
	if (Signature == Binding->end() || !Signature->is_object() || !Binding->contains("signatureId") ||
	    Binding->at("signatureId") != Mod::BuildTool::Hash::HashBytes(Signature->dump()))
	{
		throw std::runtime_error("Missing or inconsistent wasm.signature and wasm.signatureId for Blueprint API " + Id);
	}
	return *Binding;
}

// Reflected behavior methods keep their K2 signatures but use the same value
// and opaque-handle projection as generated WASM. An author editor has no
// game frame, so its method bodies always leave the explicit failure outcome.
void WriteBehaviorAPI(std::ostringstream& Header, std::ostringstream& Source, const Json& API,
                      const std::map<std::string, std::string>& Views,
                      const std::map<std::string, std::string>& Signatures, const std::string& Name,
                      const std::string& APIMacro, const std::string& Plugin, bool bGameHost)
{
	const auto Method = JsonDocument::Text(API, "name");
	const auto Entry = "K2_" + Method;
	const auto Outcome = "E" + Plugin + "CallOutcome";
	const auto Target = [&](const std::string& Id)
	{
		const auto& Hash = Signatures.at(Id);
		return "FName(TEXT(" + CppLiteral::Literal(Id) + ")), " +
		       (Hash.empty() ? "nullptr" : "TEXT(" + CppLiteral::Literal(Hash) + ")");
	};
	const auto Append = [](std::string& List, const std::string& Element)
	{
		if (!List.empty())
		{
			List += ", ";
		}
		List += Element;
	};
	std::string Parameters, Arguments;
	std::ostringstream Encode;
	std::size_t Index = 0;
	for (const auto& Parameter : API.at("parameters"))
	{
		const auto Arg = "Arg" + std::to_string(Index++);
		const auto Kind = JsonDocument::Text(Parameter, "kind");
		std::string Type;
		if (Kind == "Scalar")
		{
			Type = JsonDocument::Text(Parameter, "cppType");
			Encode << "\tInput.Add(" << Arg << ");\n";
		}
		else if (Kind == "StringInput")
		{
			Type = "const FString&";
			Encode << "\tInput.AddText(" << Arg << ");\n";
		}
		else if (Kind == "ObjectInput")
		{
			// An engine object outside the published view is selected by alias.
			Type = "const FString&";
			Encode << "\tInput.AddAlias(Owner, " << Arg << ", TEXT("
			       << CppLiteral::Literal(JsonDocument::Text(Parameter, "class")) << "));\n";
		}
		else if (Kind == "ObjectReference")
		{
			const auto Id = JsonDocument::Text(Parameter, "typeId");
			Type = Views.at(Id) + "*";
			Encode << "\t{\n\t\tuint64 ArgumentContext = 0, ArgumentObject = 0;\n"
			       << "\t\tif (" << Arg << " && (!IsValid(" << Arg << ") || !ResolveBehaviorArgument(*Owner, *" << Arg
			       << ", " << Target(Id) << ", ArgumentContext, ArgumentObject))) { return; }\n"
			       << "\t\tInput.Add(ArgumentObject);\n\t}\n";
		}
		else
		{
			throw std::runtime_error("Unsupported Blueprint parameter for " + Method);
		}
		Append(Parameters, Type + " " + Arg);
		Append(Arguments, Arg);
	}

	const auto& Result = API.at("result");
	const auto ResultKind = JsonDocument::Text(Result, "kind");
	const bool bObject = ResultKind == "ObjectReference";
	const bool bValue = ResultKind != "Void";
	std::string ResultClass, ResultType, Signature = Parameters;
	if (bValue)
	{
		if (!bObject && ResultKind != "Scalar")
		{
			throw std::runtime_error("Unsupported Blueprint result for " + Method);
		}
		ResultClass = bObject ? Views.at(JsonDocument::Text(Result, "typeId")) : JsonDocument::Text(Result, "cppType");
		ResultType = ResultClass + (bObject ? "*" : "");
		Append(Signature, ResultType + "& Value");
		Append(Arguments, "Value");
	}
	Append(Signature, Outcome + "& Outcome");
	Append(Arguments, "Outcome");
	const auto Return = bValue ? "TOptional<" + ResultType + ">" : std::string("bool");
	const auto& Binding = PublishedAPIBinding(API);
	const auto Id = CppLiteral::Literal(JsonDocument::Text(Binding, "operationId"));
	Header << "\t" << CppLiteral::LineDoc << " Calls the published API in the active receiver frame.\n"
	       << "\t" << APIMacro << " " << Return << " " << Method << "(" << Parameters << ");\n"
	       << "\t" << CppLiteral::LineDoc << " Returns a cleared value and Failed outside a valid binding.\n";
	if (API.at("blueprint").get<bool>())
	{
		Header << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|" << Plugin
		       << "\", meta = (DisplayName = " << CppLiteral::Literal(JsonDocument::Text(API, "displayName"))
		       << ", ExpandEnumAsExecs = \"Outcome\", Keywords = " << Id << "))\n";
	}
	Header << "\t" << APIMacro << " void " << Entry << "(" << Signature << ");\n\n";
	Source << "\n" << Return << " " << Name << "::" << Method << "(" << Parameters << ")\n{\n";
	if (bValue)
	{
		Source << "\t" << ResultType << " Value{};\n";
	}
	Source << "\t" << Outcome << " Outcome = " << Outcome << "::Failed;\n\t" << Entry << "(" << Arguments << ");\n";
	if (bValue)
	{
		Source << "\tif (Outcome == " << Outcome << "::Succeeded) { return " << Return << "(Value); }\n\treturn {};\n";
	}
	else
	{
		Source << "\treturn Outcome == " << Outcome << "::Succeeded;\n";
	}
	Source << "}\n\nvoid " << Name << "::" << Entry << "(" << Signature << ")\n{\n"
	       << "\tOutcome = " << Outcome << "::Failed;\n";
	if (bValue)
	{
		Source << "\tValue = {};\n";
	}
	if (bGameHost)
	{
		const auto TypeId = JsonDocument::Text(API, API.contains("provider") ? "nativeProviderTypeId" : "targetTypeId");
		Source << "\tif (!IsInGameThread()) { return; }\n\tUObject* Owner = GetBehaviorOwner();\n"
		       << "\tuint64 Context = 0, Object = 0;\n"
		       << "\tif (!Mod::BP::IsCurrentOwner(Owner) || !ResolveBehaviorTarget(" << Target(TypeId)
		       << ", Context, Object)) { return; }\n"
		       << "\tMod::BP::FArguments Input(Object);\n"
		       << Encode.str() << "\tTArray<uint8> Output;\n\tif (!Input.Call(Owner, TEXT(" << Id << "), TEXT("
		       << CppLiteral::Literal(JsonDocument::Text(Binding, "signatureId")) << "), Output)) { return; }\n";
		if (bObject)
		{
			Source << "\tuint64 Token = 0;\n"
			       << "\tif (!Mod::BP::FArguments::Read(Output, Token) || !Token) { return; }\n"
			       << "\tValue = Cast<" << ResultClass << ">(WrapBehaviorResult(" << ResultClass
			       << "::StaticClass(), Context, Token));\n\tif (!Value) { return; }\n";
		}
		else if (bValue)
		{
			Source << "\tif (!Mod::BP::FArguments::Read(Output, Value)) { return; }\n";
		}
		else
		{
			Source << "\tif (!Output.IsEmpty()) { return; }\n";
		}
		Source << "\tOutcome = " << Outcome << "::Succeeded;\n";
	}
	Source << "}\n";
}

// The GameExport payload structs use FieldN in declaration order. Decode
// individual scalars so padding and bitfield storage never enter the wire.
void WriteValueFields(std::ostringstream& Source, const std::vector<Mod::Tools::ValueField>& Fields,
                      const std::string& Target)
{
	for (std::size_t Index = 0; Index < Fields.size(); ++Index)
	{
		const auto Member = Target + ".Field" + std::to_string(Index);
		if (Fields[Index].Children.empty())
		{
			Source << "\tif (!Mod::BP::FArguments::Take(Input, " << Member << ")) { return false; }\n";
		}
		else
		{
			WriteValueFields(Source, Fields[Index].Children, Member);
		}
	}
}

void WriteEventInput(std::ostringstream& Header, std::ostringstream& Source, const Json& Channel,
                     const FBehavior& Behavior, const std::map<std::string, std::string>& Views,
                     const std::string& Method, const std::string& Name, const std::string& APIMacro, bool bGameHost)
{
	const auto Kind = JsonDocument::Text(Channel, "inputType");
	std::string Type = Kind;
	if (Kind == "Struct")
	{
		Type = "F" + JsonDocument::Text(Channel.at("payload"), "blueprintType");
	}
	else if (Kind == "Object")
	{
		Type = Views.at(JsonDocument::Text(Channel.at("payload"), "viewId")) + "*";
	}
	else if (Kind != "float" && Kind != "double" && Kind != "int32" && Kind != "int64" && Kind != "bool" &&
	         Kind != "uint8")
	{
		throw std::runtime_error("Unsupported Blueprint event value for " + Method);
	}
	const auto Reader = "Read" + Method + "Payload";
	const auto Qualifier = Kind == "Object" ? "" : " const";
	Header << "\t" << CppLiteral::LineDoc << " Reads the active event only. Failure clears Value.\n"
	       << "\tUFUNCTION(" << (Kind == "Object" ? "BlueprintCallable" : "BlueprintPure")
	       << ", Category = \"Mod|Event\")\n"
	       << "\t" << APIMacro << " bool " << Reader << "(" << Type << "& Value)" << Qualifier << ";\n";
	Source << "\nbool " << Name << "::" << Reader << "(" << Type << "& Value)" << Qualifier << "\n{\n\tValue = {};\n";
	if (!bGameHost)
	{
		Source << "\treturn false;\n}\n";
		return;
	}
	Source << "\tauto Input = Mod::BP::EventInput(this, TEXT(" << CppLiteral::Literal(JsonDocument::Text(Channel, "id"))
	       << "), TEXT(" << CppLiteral::Literal(JsonDocument::Text(Channel, "signatureHash")) << "));\n";
	if (Kind == "Struct")
	{
		const auto Layout = JsonDocument::Text(Channel.at("payload"), "layout");
		Source << "\t" << Type << " Decoded{};\n";
		WriteValueFields(Source, Mod::Tools::ValueLayout::Parse(Layout), "Decoded");
		Source << "\tif (!Input.IsEmpty()) { return false; }\n\tValue = MoveTemp(Decoded);\n\treturn true;\n";
	}
	else if (Kind == "Object")
	{
		const auto& View = Views.at(JsonDocument::Text(Channel.at("payload"), "viewId"));
		Source << "\tuint64 Token = 0;\n\tif (!Mod::BP::FArguments::Read(Input, Token)) { return false; }\n"
		       << "\tif (!Token) { return true; }\n"
		       << "\tFModPayloadObject Source;\n"
		       << "\tif (!UModExtensionLibrary::GetModBehaviorSource(*this, FName(TEXT("
		       << CppLiteral::Literal(Behavior.TypeId) << ")), TEXT(" << CppLiteral::Literal(Behavior.ViewSignature)
		       << "), Source)) { return false; }\n"
		       << "\tValue = Cast<" << View << ">(MakeBoundBehavior(" << View
		       << "::StaticClass(), *this, Source.Context, Token, true));\n\treturn Value != nullptr;\n";
	}
	else
	{
		Source << "\treturn Mod::BP::FArguments::Read(Input, Value);\n";
	}
	Source << "}\n";
}

void WriteAcquisition(std::ostringstream& Header, std::ostringstream& Source, const FBehavior& Behavior,
                      const std::string& DisplayName, const std::string& Name, const std::string& APIMacro,
                      bool bGameHost)
{
	const auto Id = CppLiteral::Literal(Behavior.TypeId);
	if (!Behavior.ViewSignature.empty() || Behavior.bPlayerProvider)
	{
		Header << "\t" << CppLiteral::LineDoc << " Finds a game-authorized target in the Mod's World.\n"
		       << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|Behavior\", meta = (DefaultToSelf = \"Owner\", "
		          "HidePin = \"Owner\"))\n"
		       << "\tstatic " << APIMacro << " " << Name << "* Find" << DisplayName
		       << "(UObject* Owner, FName Alias);\n\n";
		Source << "\n"
		       << Name << "* " << Name << "::Find" << DisplayName << "(UObject* Owner, FName Alias)\n{\n"
		       << (bGameHost ? "\tif (!Mod::BP::IsCurrentOwner(Owner)) { return nullptr; }\n" : "") << "\treturn Cast<"
		       << Name << ">(FindBoundBehavior(StaticClass(), Owner, Alias, FName(TEXT(" << Id << ")), "
		       << (Behavior.bPlayerProvider ? "true" : "false") << "));\n}\n";
	}
	for (const bool bService : {false, true})
	{
		const auto& Signature = bService ? Behavior.ViewSignature : Behavior.WorldSignature;
		if (Signature.empty())
		{
			continue;
		}
		const auto Method = (bService ? "Acquire" + DisplayName + "Service" : "Acquire" + DisplayName);
		const std::string Params = bService ? "UModInstance* Mod, FName ServiceId" : "UModInstance* Mod";
		Header << "\t" << CppLiteral::LineDoc << " Acquires an authorized World " << (bService ? "service" : "provider")
		       << ".\n"
		       << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|" << (bService ? "Service" : "Behavior") << "\")\n"
		       << "\tstatic " << APIMacro << " " << Name << "* " << Method << "(" << Params << ");\n\n";
		Source << "\n"
		       << Name << "* " << Name << "::" << Method << "(" << Params << ")\n{\n"
		       << (bGameHost ? "\tif (!Mod::BP::IsCurrentOwner(Mod)) { return nullptr; }\n" : "")
		       << "\tuint64 Context = 0;\n\tuint64 Object = 0;\n"
		       << "\tif (!IsInGameThread() || !IsValid(Mod) || !Mod->"
		       << (bService ? "AcquireModService(ServiceId, " : "AcquireWorldAPI(") << "FName(TEXT(" << Id
		       << ")), TEXT(" << CppLiteral::Literal(Signature) << "), Context, Object)) { return nullptr; }\n"
		       << "\treturn Cast<" << Name << ">(MakeBoundBehavior(StaticClass(), *Mod, Context, Object, false));\n}\n";
	}
	if (Behavior.bPayload)
	{
		const auto Method = "Project" + DisplayName + "Payload";
		Header << "\t" << CppLiteral::LineDoc << " Projects an object borrowed for a manual callback.\n"
		       << "\tUFUNCTION(BlueprintPure, Category = \"Mod|Extension\", meta = (DefaultToSelf = \"Mod\"))\n"
		       << "\tstatic " << APIMacro << " " << Name << "* " << Method
		       << "(UModInstance* Mod, const FModPayloadObject& Payload);\n\n";
		Source << "\n"
		       << Name << "* " << Name << "::" << Method << "(UModInstance* Mod, const FModPayloadObject& Payload)\n{\n"
		       << (bGameHost ? "\tif (!Mod::BP::IsCurrentOwner(Mod)) { return nullptr; }\n" : "")
		       << "\tif (!IsInGameThread() || !IsValid(Mod) || Payload.ViewId != FName(TEXT(" << Id
		       << "))) { return nullptr; }\n"
		       << "\treturn Cast<" << Name
		       << ">(MakeBoundBehavior(StaticClass(), *Mod, Payload.Context, Payload.Object, true));\n}\n";
	}
}
} // namespace

void WriteBlueprintBehaviors(const Json& Contract, const std::string& Plugin, const std::string& APIMacro,
                             const std::filesystem::path& Module, bool bGameHost)
{
	std::map<std::string, FBehavior> Classes;
	std::map<std::string, std::string> TypeNames;
	for (const auto& Type : Contract.at("types"))
	{
		const auto NativeName = JsonDocument::Text(Type, "nativeClass");
		FBehavior Behavior;
		Behavior.TypeId = JsonDocument::Text(Type, "id");
		Behavior.View = JsonDocument::Text(Type, "cppName");
		Behavior.ViewSignature = Type.value("serviceSignature", "");
		Behavior.WorldSignature = Type.value("worldSubsystemSignature", "");
		TypeNames.emplace(Behavior.TypeId, NativeName);
		Behavior.Base = Type.value("nativeBaseClass", "UObject");
		Behavior.PublicHeader = BehaviorHeaderName(NativeName, Type.contains("nativeBaseClass"));
		if (!Classes.emplace(NativeName, std::move(Behavior)).second)
		{
			throw std::runtime_error("Duplicate Blueprint behavior class: " + NativeName);
		}
	}
	const Json Channels = Contract.value("extensions", Json::array());
	for (const auto& Channel : Channels)
	{
		if (Channel.contains("nativeClass"))
		{
			const auto NativeName = JsonDocument::Text(Channel, "nativeClass");
			auto& Behavior = Classes[NativeName];
			const auto Owner = PublishedOwner(Contract, Channel);
			if (!Owner.empty())
			{
				if (!Behavior.TypeId.empty() && Owner != Behavior.TypeId)
				{
					throw std::runtime_error("Conflicting Blueprint callback owner for " + NativeName);
				}
				Behavior.TypeId = Owner;
			}
			if (Behavior.PublicHeader.empty())
			{
				Behavior.PublicHeader = BehaviorHeaderName(NativeName, false);
			}
			Behavior.Channels.push_back(&Channel);
		}
	}
	for (const auto& API : Contract.at("apis"))
	{
		std::string NativeName;
		if (API.contains("provider"))
		{
			NativeName = JsonDocument::Text(API, "blueprintProviderClass");
			const auto Id = JsonDocument::Text(API, "nativeProviderTypeId");
			if (const auto [It, Added] = TypeNames.emplace(Id, NativeName); !Added && It->second != NativeName)
			{
				throw std::runtime_error("Conflicting Blueprint player provider: " + Id);
			}
			auto& Behavior = Classes[NativeName];
			if (!Behavior.TypeId.empty() && Behavior.TypeId != Id)
			{
				throw std::runtime_error("Colliding Blueprint player provider: " + NativeName);
			}
			Behavior.TypeId = Id;
			Behavior.PublicHeader = BehaviorHeaderName(NativeName, false);
			Behavior.bPlayerProvider = true;
		}
		else
		{
			NativeName = TypeNames.at(JsonDocument::Text(API, "targetTypeId"));
		}
		auto& Behavior = Classes.at(NativeName);
		Behavior.APIs.push_back(AsTypedMethod(API));
		if (API.contains("hostBlueprint"))
		{
			Behavior.WorldSignature = JsonDocument::Text(API.at("hostBlueprint"), "callingTableHash");
		}
	}
	for (const auto& Channel : Channels)
	{
		if (Channel.value("inputType", "") == "Object")
		{
			const auto Id = JsonDocument::Text(Channel.at("payload"), "viewId");
			Classes.at(TypeNames.at(Id)).bPayload = true;
		}
	}
	std::map<std::string, std::string> ViewNames, ViewSignatures;
	for (const auto& [Id, NativeName] : TypeNames)
	{
		ViewNames.emplace(Id, EditorBehaviorClassName(Classes.at(NativeName).PublicHeader));
		ViewSignatures.emplace(Id, Classes.at(NativeName).ViewSignature);
	}
	const auto File = Plugin + "ModBehaviors";
	constexpr auto License = "// Copyright (c) 2026 Nelaric Contributors\n";
	std::ostringstream Aggregate, Source, Implementations;
	const std::string RootClass = "UModBehavior";
	Aggregate << License << "/** @file " << File << ".h */\n#pragma once\n\n";
	Source << License << "#include \"" << File << ".h\"\n\n#include \"ModExtensionLibrary.h\"\n";
	Source << "#include \"ModInstance.h\"\n";
	if (bGameHost)
	{
		Source << "#include \"ModBPHost.h\"\n";
	}
	std::map<std::string, bool> Visited;
	std::set<std::string> Names;
	std::set<std::string> PublicHeaders{PortableNames::Fold(Plugin + "API.h"), PortableNames::Fold(File + ".h")};
	PublicHeaders.insert({"modbehavior.h", "modextensionlibrary.h", "modinstance.h", "modinstancesubsystem.h",
	                      "gameexportblueprintsdk.h"});
	const auto HeaderName = [&](const FBehavior& Behavior)
	{
		// The host's game headers and reflected SDK headers share a UHT manifest.
		return bGameHost ? Plugin + "Behavior_" + Behavior.PublicHeader : Behavior.PublicHeader;
	};
	const auto Write = [&](const auto& Self, const std::string& NativeName) -> void
	{
		const auto [Visit, bNew] = Visited.try_emplace(NativeName, false);
		if (!bNew)
		{
			if (!Visit->second)
			{
				throw std::runtime_error("Cyclic Blueprint behavior inheritance at " + NativeName);
			}
			return;
		}
		const auto& Behavior = Classes.at(NativeName);
		const bool bRoot = Behavior.Base == "UObject";
		if (!bRoot)
		{
			Self(Self, Behavior.Base);
		}
		const auto Name = EditorBehaviorClassName(Behavior.PublicHeader);
		if (!Names.insert(PortableNames::Fold(Name)).second)
		{
			throw std::runtime_error("Colliding Blueprint behavior class: " + Name);
		}
		const auto PublicHeader = HeaderName(Behavior);
		if (!PublicHeaders.insert(PortableNames::Fold(PublicHeader)).second)
		{
			throw std::runtime_error("Colliding Blueprint behavior header: " + PublicHeader);
		}
		std::ostringstream Header, Framework;
		Aggregate << "#include " << CppLiteral::Literal(PublicHeader) << "\n";
		Header << License << "/** @file " << PublicHeader << " */\n#pragma once\n\n"
		       << "#include " << CppLiteral::Literal(bRoot ? "ModBehavior.h" : HeaderName(Classes.at(Behavior.Base)))
		       << "\n";
		if (bRoot)
		{
			Header << "#include \"" << Plugin << "API.h\"\n";
		}
		if (!Behavior.APIs.empty())
		{
			Header << "#include \"Misc/Optional.h\"\n";
		}
		Header << "#include " << CppLiteral::Literal(PublicHeader.substr(0, PublicHeader.size() - 2) + ".generated.h")
		       << "\n\n";
		std::set<std::string> References;
		for (const auto* Channel : Behavior.Channels)
		{
			if (Channel->at("kind") == "Event" && Channel->value("inputType", "") == "Object")
			{
				References.insert(ViewNames.at(JsonDocument::Text(Channel->at("payload"), "viewId")));
			}
		}
		for (const auto& API : Behavior.APIs)
		{
			const auto Collect = [&](const Json& Value)
			{
				if (Value.at("kind") == "ObjectReference")
				{
					References.insert(ViewNames.at(JsonDocument::Text(Value, "typeId")));
				}
			};
			for (const auto& Parameter : API.at("parameters"))
			{
				Collect(Parameter);
			}
			Collect(API.at("result"));
		}
		References.erase(Name);
		for (const auto& Reference : References)
		{
			Header << "class " << Reference << ";\n";
		}
		const auto DisplayName = Behavior.PublicHeader.substr(0, Behavior.PublicHeader.size() - 2);
		const bool bExtendable = !Behavior.TypeId.empty() && !Behavior.bPlayerProvider;
		Header << CppLiteral::LineDoc << " Mod-owned behavior for the public " << NativeName << " projection.\n"
		       << "UCLASS(BlueprintType, " << (bExtendable ? "Blueprintable" : "NotBlueprintable")
		       << ", MinimalAPI, meta = (ModBehavior, ";
		if (bExtendable)
		{
			Header << "ModParentTypeId = " << CppLiteral::Literal(Behavior.TypeId) << ", ";
		}
		Header << "DisplayName = " << CppLiteral::Literal(DisplayName + " Mod Behavior") << "))\n"
		       << "class " << Name << " : public "
		       << (bRoot ? RootClass : EditorBehaviorClassName(Classes.at(Behavior.Base).PublicHeader))
		       << "\n{\n\tGENERATED_BODY()\n";
		Header << "\npublic:\n";
		WriteAcquisition(Header, Source, Behavior, DisplayName, Name, APIMacro, bGameHost);
		for (const auto& API : Behavior.APIs)
		{
			WriteBehaviorAPI(Header, Source, API, ViewNames, ViewSignatures, Name, APIMacro, Plugin, bGameHost);
		}
		auto& Internal = Framework;
		Internal << "\nprotected:\n"
		         << (bRoot ? "\tvirtual " : "\t") << "FName GetModBehaviorSourceType() const"
		         << (bRoot ? "" : " override") << "\n\t{\n\t\treturn "
		         << (bRoot ? "NAME_None" : "FName(TEXT(" + CppLiteral::Literal(Behavior.TypeId) + "))") << ";\n\t}\n";
		if (!Behavior.Channels.empty())
		{
			// Only the host registers automatic overrides from the verified
			// catalog. Explicit event subscriptions keep their existing bridge.
			for (const Json* Channel : Behavior.Channels)
			{
				const auto Id = CppLiteral::Literal(JsonDocument::Text(*Channel, "id"));
				const auto Signature = CppLiteral::Literal(JsonDocument::Text(*Channel, "signatureHash"));
				for (const auto& [Method, Stage] : BehaviorStages(*Channel))
				{
					const auto Dispatch = "Execute" + Method;
					Header << "\n\t" << CppLiteral::LineDoc << " Receives the published " << Stage << " callback.\n"
					       << "	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = \"Mod|"
					       << (Stage == "Event" ? "Event" : "Hook")
					       << "\", meta = (DisplayName = " << CppLiteral::Literal(Method) << "))\n\t";
					Header << APIMacro << " void " << Dispatch << "();\n"
					       << "\tvirtual " << APIMacro << " void " << Dispatch << "_Implementation();\n"
					       << "\tvirtual " << APIMacro << " void " << Method << "();\n";
					Implementations << "\nvoid " << Name << "::" << Dispatch << "_Implementation()\n{\n\t" << Method
					                << "();\n}\n"
					                << "\nvoid " << Name << "::" << Method << "()\n{\n}\n";
					if (Stage == "Event")
					{
						WriteEventInput(Header, Implementations, *Channel, Behavior, ViewNames, Method, Name, APIMacro,
						                bGameHost);
						Header << "\t" << CppLiteral::LineDoc << " Subscribes to the exported Event on this behavior.\n"
						       << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|Event\")\n"
						       << "\t" << APIMacro << " int32 Bind" << Method
						       << "(const FModBehaviorEvent& Callback, FModExtensionToken& Token);\n";
						Implementations << "\nint32 " << Name << "::Bind" << Method
						                << "(const FModBehaviorEvent& Callback, FModExtensionToken& Token)\n{\n"
						                << (bGameHost ? "\tif (!Mod::BP::IsCurrentOwner(GetBehaviorOwner())) "
						                                "{ Token = {}; return -1; }\n"
						                              : "")
						                << "\treturn BindBehaviorEvent(FName(TEXT(" << Id << ")), TEXT(" << Signature
						                << "), GetModBehaviorSourceType(), Callback, Token);\n}\n";
					}
				}
			}
		}
		Header << Framework.str() << "};\n\n";
		GeneratedFile::WriteSource(Module / "Public" / PublicHeader, Header.str());
		Visit->second = true;
	};
	for (const auto& [NativeName, Behavior] : Classes)
	{
		Write(Write, NativeName);
	}
	GeneratedFile::WriteSource(Module / "Public" / (File + ".h"), Aggregate.str());
	WriteBlueprintCatalog(Module, APIMacro, File + ".h", Classes, bGameHost);
	GeneratedFile::WriteSource(Module / "Private" / (File + ".cpp"), Source.str() + Implementations.str());
}
} // namespace Mod::SDKTool
