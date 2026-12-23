// Copyright (c) 2026 Nelaric Contributors
#include "NativeSDKWriter.h"

#include "Execution/WorkflowPlan.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "SDK/Editor/DevelopmentEditorResources.h"
#include "SDK/Generation/BehaviorStages.h"
#include "SDK/Generation/CppLiteral.h"
#include "SDK/Generation/GeneratedFile.h"
#include "Common/NativeHookLayout.h"
#include "Common/ValueLayout.h"
#include "../../../../Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"

#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace
{
constexpr auto License = "// Copyright (c) 2026 Nelaric Contributors\n";
constexpr std::string_view ResourcePrefix = "NativeSDK/";

struct FBehavior
{
	std::string TypeId;
	std::string Base = "UObject";
	std::string Header;
	std::vector<const Json*> APIs;
	std::vector<const Json*> Channels;
};

std::string ExtensionIdentifier(const std::string& Id)
{
	std::string Result = "UMF_Ext_";
	for (const unsigned char C : Id)
	{
		Result += std::isalnum(C) ? static_cast<char>(C) : '_';
	}
	return Result;
}

void WriteChannel(std::ostream& Out, const std::string& Owner, const Json& Channel)
{
	const auto Symbol = ExtensionIdentifier(JsonDocument::Text(Channel, "id"));
	Out << "\tstruct " << Symbol << "Channel\n\t{\n"
	    << "\t\tstatic constexpr const char* Id = " << Symbol << "_ID;\n"
	    << "\t\tstatic constexpr const char* Signature = " << Symbol << "_SIGNATURE;\n"
	    << "\t\tusing FValue = " << Symbol << "_Value;\n"
	    << "\t\tstatic constexpr uint32 Width = " << Symbol << "_WIDTH;\n\n"
	    << "\t\ttemplate <class T, uint32 Stage> static consteval FExtensionOptions Options()\n\t\t{\n"
	    << "\t\t\tif constexpr (requires { { T::ConfigureExtension(Id, Stage) } -> "
	       "std::same_as<FExtensionOptions>; })\n\t\t\t{\n"
	    << "\t\t\t\treturn T::ConfigureExtension(Id, Stage);\n\t\t\t}\n"
	    << "\t\t\treturn {Stage == UMF_ExtensionOn ? UMF_ExtensionWrap : UMF_ExtensionObserve, 0, {}, {}};\n\t\t}\n";
	for (const auto& [Method, Stage] : BehaviorStages(Channel))
	{
		Out << "\n\t\ttemplate <class C> static auto Owner_" << Method << "(void (C::*)())\n"
		    << "\t\t    -> std::bool_constant<!std::is_same_v<C, " << Owner << ">>;\n"
		    << "\t\ttemplate <class T> static consteval bool Overrides_" << Method << "()\n\t\t{\n"
		    << "\t\t\tif constexpr (requires { Owner_" << Method << "(&T::" << Method << "); })\n"
		    << "\t\t\t{\n\t\t\t\treturn decltype(Owner_" << Method << "(&T::" << Method << "))::value;\n\t\t\t}\n"
		    << "\t\t\telse if constexpr (requires { typename T::Super; } && !std::is_same_v<T, " << Owner
		    << ">)\n\t\t\t{\n\t\t\t\treturn Overrides_" << Method << "<typename T::Super>();\n\t\t\t}\n"
		    << "\t\t\treturn false;\n\t\t}\n";
	}
	Out << "\n\t\ttemplate <class T> static void Register(FClass& Class)\n\t\t{\n";
	for (const auto& [Method, Stage] : BehaviorStages(Channel))
	{
		Out << "\t\t\tif constexpr (Overrides_" << Method << "<T>())\n\t\t\t{\n"
		    << "\t\t\t\tRegisterOverride<T, " << Owner << ", &" << Owner << "::" << Method << ", " << Symbol
		    << "Channel, UMF_Extension" << Stage << ">(Class);\n\t\t\t}\n";
	}
	Out << "\t\t}\n\t};\n\n";
}

namespace Wire = Mod::Wasm::Protocol;

/// Emit from the same names and bounds the runtime uses to inspect imports.
std::string WireHeader()
{
	std::ostringstream Out;
	Out << License << "#pragma once\n#include <stdint.h>\n"
	    << "#if !defined(__wasm32__)\n#error This SDK targets wasm32.\n#endif\n"
	    << "namespace Mod::Native::Wire\n{\n"
	    << "inline constexpr char InstanceType[] = " << CppLiteral::Literal(Wire::InstanceType) << ";\n"
	    << "inline constexpr uint32_t Version = " << Wire::Version << "u;\n"
	    << "inline constexpr uint32_t ServiceDispatch = " << Wire::ServiceDispatch << "u;\n"
	    << "inline constexpr uint32_t AssetCall = " << Wire::AssetCall << "u;\n"
	    << "inline constexpr uint32_t AssetDispatch = " << Wire::AssetDispatch << "u;\n"
	    << "inline constexpr uint32_t MaxDepth = " << Wire::MaxDepth << "u;\n"
	    << "inline constexpr uint32_t MaxBytes = " << Wire::MaxBytes << "u;\n";
	for (unsigned I = 0; I < Wire::ServiceCount; ++I)
	{
		Out << "inline constexpr uint32_t " << Wire::Services[I] << " = " << I << "u;\n";
	}
	Out << "inline constexpr uint8_t Continue = " << Wire::Continue << ", Write = " << Wire::Write
	    << ", Stop = " << Wire::Stop << ";\n";
	for (const auto& Import : {Wire::Invoke, Wire::Next})
	{
		Out << "extern \"C\" __attribute__((import_module(\"" << Wire::Module << "\"), import_name(\"" << Import.Name
		    << "\"))) int32_t " << (std::string_view(Import.Name) == Wire::Invoke.Name ? "Invoke(uint32_t, " : "Next(")
		    << "const uint8_t*, uint32_t, uint8_t*, uint32_t);\n";
	}
	Out << "}\n";
	for (const auto& Function : Wire::Exports)
	{
		std::string Name(Function.Name + std::string_view("umf_").size());
		for (char& C : Name)
		{
			C = static_cast<char>(std::toupper(static_cast<unsigned char>(C)));
		}
		Out << "#define UMF_WASM_" << Name << " __attribute__((export_name(\"" << Function.Name << "\")))\n";
	}
	return Out.str();
}

struct FWireField
{
	std::string Name;
	std::string Type;
};

/// Emit named members for the SDK, with a separate codec for wire order.
void WriteFields(std::ostream& Out, const std::vector<Tools::ValueField>& Fields, const std::string& Prefix,
                 std::vector<FWireField>& Flat)
{
	for (const auto& Field : Fields)
	{
		PortableNames::Identifier(Field.Name);
		if (!Field.Children.empty())
		{
			Out << "\tstruct {\n";
			WriteFields(Out, Field.Children, Prefix + Field.Name + ".", Flat);
			Out << "\t} " << Field.Name << ";\n";
			continue;
		}
		const std::string Type = Field.Scalar == "FloatProperty"    ? "float"
		                         : Field.Scalar == "DoubleProperty" ? "double"
		                         : Field.Scalar == "IntProperty"    ? "int32"
		                         : Field.Scalar == "Int64Property"  ? "int64"
		                         : Field.Scalar == "BoolProperty"   ? "bool"
		                                                            : "uint8";
		Out << "\t" << Type << " " << Field.Name << ";\n";
		Flat.push_back({Prefix + Field.Name, Type});
	}
}

std::size_t ScalarWidth(const std::string& Name)
{
	if (const auto* Scalar = Tools::FindNativeHookScalar(Name))
	{
		return Scalar->Size;
	}
	throw std::runtime_error("Unsupported WASM projected scalar: " + Name);
}

// Compact field order for preflight range checks. The game independently
// decodes according to the published signature, never a guest-supplied type.
std::string WireShape(const Json& API)
{
	const auto Field = [](const Json& Value) -> char
	{
		const auto Kind = JsonDocument::Text(Value, "kind");
		if (Kind == "StringInput")
		{
			return 's';
		}
		if (Kind == "ObjectReference" || Kind == "ObjectInput")
		{
			return 'o';
		}
		if (Kind == "Void")
		{
			return 'v';
		}
		const auto Type = JsonDocument::Text(Value, "cppType");
		return Type == "bool" ? 'b' : static_cast<char>('0' + ScalarWidth(Type));
	};
	const auto Shape = JsonDocument::Text(API, "shape");
	if (Shape == "ObjectGetter")
	{
		return "oo";
	}
	if (Shape == "FloatMethod")
	{
		return "o44";
	}
	std::string Result = "o";
	for (const auto& Parameter : API.at("parameters"))
	{
		Result += Field(Parameter);
	}
	Result += Field(API.at("result"));
	return Result;
}

void WritePayload(std::ostream& Out, const Json& Channel)
{
	const auto Symbol = ExtensionIdentifier(JsonDocument::Text(Channel, "id"));
	const auto Name = Symbol + "_Value";
	const auto Kind = Channel.contains("payload") ? Channel.at("payload").value("kind", "") : "";
	Out << "inline constexpr char " << Symbol << "_ID[] = " << CppLiteral::Literal(JsonDocument::Text(Channel, "id"))
	    << ";\ninline constexpr char " << Symbol
	    << "_SIGNATURE[] = " << CppLiteral::Literal(JsonDocument::Text(Channel, "signatureHash")) << ";\n";
	std::size_t Width = 0;
	if (Kind == "Struct" || Kind == "NativeCall")
	{
		const auto& Payload = Channel.at("payload");
		std::vector<FWireField> Fields;
		Out << "struct " << Name << "\n{\n";
		if (Kind == "Struct")
		{
			const auto Layout = JsonDocument::Text(Payload, "layout");
			WriteFields(Out, Tools::ValueLayout::Parse(Layout), {}, Fields);
		}
		else
		{
			for (const auto& Type : Payload.at("arguments"))
			{
				Fields.push_back({"Arg" + std::to_string(Fields.size()), Type.get<std::string>()});
			}
			const auto Result = JsonDocument::Text(Payload, "result");
			Fields.push_back(Result == "void" ? FWireField{"Reserved", "uint8"} : FWireField{"Result", Result});
			for (const auto& Field : Fields)
			{
				Out << "\t" << Field.Type << " " << Field.Name << ";\n";
			}
		}
		Out << "};\nnamespace Mod::Native\n{\ntemplate <> struct TCodec<" << Name << ">\n{\n"
		    << "\tstatic void Encode(FBytes& Bytes, const " << Name << "& Value)\n\t{\n";
		for (const auto& Field : Fields)
		{
			Width += ScalarWidth(Field.Type);
			Out << "\t\tPut(Bytes, Value." << Field.Name << ");\n";
		}
		Out << "\t}\n\tstatic " << Name << " Decode(std::span<const uint8>& Bytes)\n\t{\n\t\t" << Name << " Value{};\n";
		for (const auto& Field : Fields)
		{
			Out << "\t\tValue." << Field.Name << " = Take<" << Field.Type << ">(Bytes);\n";
		}
		Out << "\t\treturn Value;\n\t}\n};\n}\n";
	}
	else
	{
		const auto Type = Kind == "Object" ? std::string("uint64") : JsonDocument::Text(Channel, "inputType");
		Width = ScalarWidth(Type);
		Out << "using " << Name << " = " << Type << ";\n";
	}
	Out << "inline constexpr uint32 " << Symbol << "_WIDTH = " << Width << "u;\n";
}

void WriteMethod(std::ostream& Class, std::ostream& Bodies, const std::string& Owner, const Json& API,
                 const std::map<std::string, std::string>& Classes, std::size_t Slot)
{
	const auto Name = JsonDocument::Text(API, "name");
	const auto Shape = JsonDocument::Text(API, "shape");
	std::string Parameters, Encode;
	std::string ResultType = "void";
	bool bObject = false;
	if (Shape == "ObjectGetter")
	{
		ResultType = "Mod::Native::TGameObject<" + Classes.at(JsonDocument::Text(API, "resultTypeId")) + ">";
		bObject = true;
	}
	else if (Shape == "FloatMethod")
	{
		Parameters = "float Value";
		Encode = "\tMod::Native::Put(Input, Value);\n";
		ResultType = "float";
	}
	else
	{
		size_t Index = 0;
		for (const auto& Param : API.at("parameters"))
		{
			const auto Kind = JsonDocument::Text(Param, "kind");
			const auto Arg = "Arg" + std::to_string(Index++);
			Parameters += Parameters.empty() ? "" : ", ";
			if (Kind == "StringInput")
			{
				Parameters += "FStringView " + Arg;
				Encode += "\tMod::Native::PutText(Input, " + Arg + ");\n";
			}
			else if (Kind == "ObjectReference")
			{
				Parameters +=
				    "const Mod::Native::TGameObject<" + Classes.at(JsonDocument::Text(Param, "typeId")) + ">& " + Arg;
				Encode += "\tMod::Native::Put(Input, " + Arg + ".GetHandle().Object);\n";
			}
			else if (Kind == "ObjectInput")
			{
				Parameters += "Mod::Native::FAssetArgument " + Arg;
				Encode += "\tMod::Native::Put(Input, " + Arg + ".Token(" +
				          CppLiteral::Literal(JsonDocument::Text(Param, "class")) + "));\n";
			}
			else if (Kind == "Scalar")
			{
				const auto Type = JsonDocument::Text(Param, "cppType");
				ScalarWidth(Type);
				Parameters += Type + " " + Arg;
				Encode += "\tMod::Native::Put(Input, " + Arg + ");\n";
			}
			else
			{
				throw std::runtime_error("Unsupported WASM parameter for " + Name);
			}
		}
		const auto& Result = API.at("result");
		const auto Kind = JsonDocument::Text(Result, "kind");
		if (Kind == "ObjectReference")
		{
			ResultType = "Mod::Native::TGameObject<" + Classes.at(JsonDocument::Text(Result, "typeId")) + ">";
			bObject = true;
		}
		else if (Kind == "Scalar")
		{
			ResultType = JsonDocument::Text(Result, "cppType");
			ScalarWidth(ResultType);
		}
		else if (Kind != "Void")
		{
			throw std::runtime_error("Unsupported WASM result for " + Name);
		}
	}
	const auto Qualifier = API.value("nativeConst", false) ? " const" : "";
	Class << "\t/// Calls the explicitly exported game operation.\n"
	      << "\t" << ResultType << " " << Name << "(" << Parameters << ")" << Qualifier << ";\n";
	Bodies << "inline " << ResultType << " " << Owner << "::" << Name << "(" << Parameters << ")" << Qualifier
	       << "\n{\n\tconst auto Target = GetGameTarget("
	       << (API.contains("nativeProviderTypeId")
	               ? CppLiteral::Literal(JsonDocument::Text(API, "nativeProviderTypeId"))
	               : "")
	       << ");\n\tMod::Native::FBytes Input;\n\tMod::Native::Put(Input, Target.Object);\n"
	       << Encode;
	const auto Call = "Mod::Native::Request<" + std::string(bObject ? "uint64" : ResultType) + ">(" +
	                  std::to_string(Slot) + "u, Input)";
	if (bObject)
	{
		Bodies << "\treturn " << ResultType << "({Target.Context, " << Call << "});\n";
	}
	else
	{
		Bodies << "\treturn " << Call << ";\n";
	}
	Bodies << "}\n\n";
}
} // namespace

void WriteNativeSDK(const SDKRequest& Request, const fs::path& Directory)
{
	const Json& Contract = Request.Contract;
	if (Contract.value("nativeAuthoringVersion", -1) != 1)
	{
		return;
	}
	const auto& Channels = Contract.contains("extensions") ? Contract.at("extensions") : Json::array();
	const auto& Description = Contract.at("wasm");
	if (Description.at("version") != Wire::Version || Description.at("module") != Wire::Module)
	{
		throw std::runtime_error("Incompatible SDK WASM protocol.");
	}
	const fs::path Include = Directory / "Include" / "SDK" / "Public";
	std::map<std::string, std::string> Classes;
	std::map<std::string, FBehavior> Behaviors;
	std::set<std::string> Filenames{"uobject.h",         "modinstance.h", "gamenativesdk.h",
	                                "modreflection.h",   "modarchive.h",  "modnativesdk.h",
	                                "modextensionabi.h", "modwasmabi.h",  "modasset.h"};
	for (const auto& Type : Contract.at("types"))
	{
		const auto Name = JsonDocument::Text(Type, "nativeClass");
		PortableNames::Identifier(Name);
		const auto Id = JsonDocument::Text(Type, "id");
		const auto Header = BehaviorHeaderName(Name, Type.contains("nativeBaseClass"));
		const auto Folded = PortableNames::Fold(Header);
		if (!Filenames.insert(Folded).second || Behaviors.contains(Name))
		{
			throw std::runtime_error("Colliding Native SDK type or header: " + Name);
		}
		Classes.emplace(Id, Name);
		auto& Behavior = Behaviors[Name];
		Behavior.TypeId = Id;
		Behavior.Base = Type.value("nativeBaseClass", "UObject");
		Behavior.Header = Header;
	}
	for (const auto& Channel : Channels)
	{
		if (Channel.contains("nativeClass"))
		{
			const auto Name = JsonDocument::Text(Channel, "nativeClass");
			PortableNames::Identifier(Name);
			auto& Behavior = Behaviors[Name];
			if (Behavior.TypeId.empty())
			{
				Behavior.TypeId = JsonDocument::Text(Channel, "sourceTypeId");
			}
			Behavior.Channels.push_back(&Channel);
		}
	}
	std::vector<const Json*> PlayerProviders;
	std::map<const Json*, std::size_t> Slots;
	std::ostringstream Operations;
	Operations << "namespace Mod::Native\n{\ninline void RegisterGameAPIs(FProgram& Program)\n{\n\t(void)Program;\n";
	for (const auto& API : Contract.at("apis"))
	{
		const auto& Binding = API.at("operation");
		if (Binding.at("operationId") != API.at("id"))
		{
			throw std::runtime_error("Mismatched SDK operation identity.");
		}
		Slots.emplace(&API, Wire::ServiceCount + Slots.size());
		Operations << "\tProgram.APIs.push_back({" << CppLiteral::Literal(JsonDocument::Text(API, "id")) << ", "
		           << CppLiteral::Literal(JsonDocument::Text(Binding, "signatureId")) << ", "
		           << CppLiteral::Literal(WireShape(API)) << "});\n";
		if (API.contains("targetTypeId"))
		{
			Behaviors.at(Classes.at(JsonDocument::Text(API, "targetTypeId"))).APIs.push_back(&API);
		}
		else if (API.contains("nativeProviderTypeId"))
		{
			PlayerProviders.push_back(&API);
		}
	}

	std::ostringstream Header, Bodies, Adapters;
	Header << License << "#pragma once\n\n#include \"ModNativeSDK.h\"\n\n";
	Operations << "}\n}\n";
	GeneratedFile::WriteSource(Include / "ModWasmABI.h", WireHeader());
	for (const auto& Channel : Channels)
	{
		WritePayload(Header, Channel);
	}
	Json Registry{{"version", Wire::Version},
	              {"factoryPrefix", Wire::FactoryPrefix},
	              {"lifecycleSignature", Wire::LifecycleSignature},
	              {"types", Json::array()}};
	Registry["aliases"] = EditorBehaviorAliases(Contract);
	Json LifecycleMethods = Json::array();
	for (const auto* Name : {"OnModLoadCompleted", "OnModRegister", "OnModBind", "OnModWorldReady", "OnModWorldClosing",
	                         "OnModBeforeUnload"})
	{
		LifecycleMethods.push_back({{"method", Name},
		                            {"operationId", Name},
		                            {"signatureId", Wire::LifecycleSignature},
		                            {"stage", "Lifecycle"}});
	}
	Registry["types"].push_back({{"class", "UModInstance"},
	                             {"id", Wire::InstanceType},
	                             {"scope", "GameInstance"},
	                             {"callbacks", LifecycleMethods}});
	for (const auto& [Name, Behavior] : Behaviors)
	{
		Json Methods = Json::array();
		for (const auto* Channel : Behavior.Channels)
		{
			for (const auto& [Method, Stage] : BehaviorStages(*Channel))
			{
				Methods.push_back({{"method", Method},
				                   {"operationId", Channel->at("id")},
				                   {"signatureId", Channel->at("signatureHash")},
				                   {"stage", Stage},
				                   {"checker", ExtensionIdentifier(JsonDocument::Text(*Channel, "id")) + "Channel"}});
			}
		}
		Registry["types"].push_back({{"class", Name},
		                             {"id", Behavior.TypeId},
		                             {"base", Behavior.Base},
		                             {"scope", "World"},
		                             {"callbacks", Methods}});
	}
	Mod::BuildTool::File::WriteFileAtomically(Include / "ModWasmTypes.json", Registry.dump(2) + "\n");
	Header << "\n";
	for (const auto& [Name, Behavior] : Behaviors)
	{
		Header << "class " << Name << ";\n";
	}
	for (const auto& [Alias, Name] : EditorBehaviorAliases(Contract))
	{
		Header << "using " << Alias << " = " << Name << ";\n";
	}
	Header << "\n";
	if (!PlayerProviders.empty())
	{
		Header << "/// Calls explicit APIs on a game-authorized local-player provider.\n"
		       << "class FGamePlayer\n{\npublic:\n"
		       << "\texplicit FGamePlayer(FString InAlias) : Alias(std::move(InAlias)) {}\n";
		for (const auto* API : PlayerProviders)
		{
			WriteMethod(Header, Bodies, "FGamePlayer", *API, Classes, Slots.at(API));
		}
		Header << "\nprivate:\n"
		       << "\tMod::Native::FGameHandle GetGameTarget(FStringView Type) const\n\t{\n"
		       << "\t\treturn Mod::Native::Resolve(Mod::Native::Wire::FindPlayerProvider, Alias, Type);\n"
		       << "\t}\n\tFString Alias;\n};\n\n";
	}
	// The author class can grant every channel access with one friend declaration.
	Adapters << "namespace Mod::Native\n{\n"
	         << "/// Owns the generated channel types that inspect behavior overrides.\n"
	         << "struct FExtensionChannels\n{\n";
	std::map<std::string, bool> Visited;
	std::vector<std::string> OrderedBehaviors;
	const auto Visit = [&](const auto& Self, const std::string& Name) -> void
	{
		const auto [It, Added] = Visited.try_emplace(Name, false);
		if (!Added)
		{
			if (!It->second)
			{
				throw std::runtime_error("Cyclic Native SDK inheritance at " + Name);
			}
			return;
		}
		const auto Class = Behaviors.find(Name);
		if (Class == Behaviors.end())
		{
			throw std::runtime_error("Unknown Native SDK base class: " + Name);
		}
		if (Class->second.Base != "UObject")
		{
			Self(Self, Class->second.Base);
		}
		OrderedBehaviors.push_back(Name);
		It->second = true;
	};
	for (const auto& [Name, Behavior] : Behaviors)
	{
		Visit(Visit, Name);
	}
	struct BehaviorCode
	{
		std::string Declaration;
		std::string Definitions;
		std::string Bindings;
		std::set<std::string> Methods;
	};
	Tools::WorkflowPlan Render;
	std::map<std::string, Tools::ArtifactRef<BehaviorCode>> Types;
	for (const auto& Name : OrderedBehaviors)
	{
		const auto& Behavior = Behaviors.at(Name);
		if (Name == "UObject" || Name == "UModInstance")
		{
			throw std::runtime_error("Invalid Native SDK behavior name: " + Name);
		}
		const auto File = Behavior.Header.empty() ? BehaviorHeaderName(Name, false) : Behavior.Header;
		if (Behavior.Header.empty() && !Filenames.insert(PortableNames::Fold(File)).second)
		{
			throw std::runtime_error("Colliding Native SDK type or header: " + Name);
		}
		const auto* Base = Behavior.Base == "UObject" ? nullptr : &Types.at(Behavior.Base);
		auto Type = Render.Add(
		    [&, Name, File, Base]
		    {
			    const auto& Behavior = Behaviors.at(Name);
			    std::ostringstream Header, Bodies, Adapters;
			    BehaviorCode Code;
			    Header << "/// Public game behavior from the SDK contract.\nclass " << Name << " : public "
			           << Behavior.Base << "\n{\npublic:\n"
			           << "\tusing UMFInterface = " << Name << ";\n"
			           << "\tusing Super = " << Behavior.Base << ";\n"
			           << "\tstatic constexpr FStringView GameTypeId = " << CppLiteral::Literal(Behavior.TypeId)
			           << ";\n"
			           << "\tstatic const UClass& StaticClass()\n\t{\n\t\tstatic const UClass Type("
			           << CppLiteral::Literal(Name) << ", &Super::StaticClass(), true);\n\t\treturn Type;\n\t}\n"
			           << "\tconst UClass& GetClass() const override { return StaticClass(); }\n";
			    for (const auto* API : Behavior.APIs)
			    {
				    WriteMethod(Header, Bodies, Name, *API, Classes, Slots.at(API));
			    }
			    auto& Methods = Code.Methods;
			    if (Base)
			    {
				    Methods = Base->Get().Methods;
			    }
			    for (const auto* API : Behavior.APIs)
			    {
				    const auto Method = JsonDocument::Text(*API, "name");
				    if (!Methods.insert(Method).second)
				    {
					    throw std::runtime_error("Colliding Native SDK member " + Name + "::" + Method);
				    }
			    }
			    for (const auto* Channel : Behavior.Channels)
			    {
				    const auto Symbol = ExtensionIdentifier(JsonDocument::Text(*Channel, "id"));
				    for (const auto& [Method, Stage] : BehaviorStages(*Channel))
				    {
					    if (!Methods.insert(Method).second)
					    {
						    throw std::runtime_error("Colliding hook or event member " + Name + "::" + Method);
					    }
					    Header << "\tusing F" << Method << "Value = " << Symbol << "_Value;\n"
					           << "\tvirtual void " << Method << "() {}\n";
					    if (Stage == "Event")
					    {
						    Header << "\ttemplate <auto Method, class T> static Mod::Native::FDelegateHandle Bind_"
						           << Method << "(T& Receiver);\n";
						    Bodies << "template <auto Method, class T> Mod::Native::FDelegateHandle " << Name
						           << "::Bind_" << Method << "(T& Receiver)\n{\n"
						           << "\treturn Mod::Native::BindDelegate<T, Method, Mod::Native::FExtensionChannels::"
						           << Symbol << "Channel>(Receiver);\n}\n\n";
					    }
				    }
				    WriteChannel(Adapters, Name, *Channel);
			    }
			    Header << "\npublic:\n\ttemplate <class T> static void UMFRegister(Mod::Native::FClass& Class);\n"
			           << "};\n\n";
			    Bodies << "template <class T> void " << Name << "::UMFRegister(Mod::Native::FClass& Class)\n{\n";
			    if (Behavior.Base != "UObject")
			    {
				    Bodies << "\t" << Behavior.Base << "::UMFRegister<T>(Class);\n";
			    }
			    else if (Behavior.Channels.empty())
			    {
				    Bodies << "\t(void)Class;\n";
			    }
			    for (const auto* Channel : Behavior.Channels)
			    {
				    const auto Symbol = ExtensionIdentifier(JsonDocument::Text(*Channel, "id"));
				    Bodies << "\tMod::Native::FExtensionChannels::" << Symbol << "Channel::Register<T>(Class);\n";
			    }
			    Bodies << "}\n\n";
			    GeneratedFile::WriteSource(Include / File,
			                               std::string(License) + "#pragma once\n#include \"GameNativeSDK.h\"\n");
			    Code.Declaration = std::move(Header).str();
			    Code.Definitions = std::move(Bodies).str();
			    Code.Bindings = std::move(Adapters).str();
			    return Code;
		    },
		    Base ? std::vector<Tools::TaskId>{Base->Producer()} : std::vector<Tools::TaskId>{});
		Types.emplace(Name, std::move(Type));
	}
	Render.Run();
	for (const auto& Name : OrderedBehaviors)
	{
		const auto& Code = Types.at(Name).Get();
		Header << Code.Declaration;
		Bodies << Code.Definitions;
		Adapters << Code.Bindings;
	}
	for (const auto& Lifecycle : LifecycleMethods)
	{
		const auto Method = JsonDocument::Text(Lifecycle, "method");
		Adapters << "\ttemplate <class T> static consteval bool Overrides_" << Method << "()\n\t{\n"
		         << "\t\treturn !std::is_same_v<decltype(&T::" << Method << "), decltype(&UModInstance::" << Method
		         << ")>;\n\t}\n";
	}
	Adapters << "\ttemplate <class T> static void Lifecycle(FClass& Class)\n\t{\n";
	for (const auto& Lifecycle : LifecycleMethods)
	{
		const auto Method = JsonDocument::Text(Lifecycle, "method");
		Adapters << "\t\tif constexpr (Overrides_" << Method << "<T>())\n\t\t{\n"
		         << "\t\t\tClass.Callbacks.push_back({\"" << Method << "\", \"" << Wire::LifecycleSignature
		         << "\", \"Lifecycle\", {}, 0, [](UObject& Object) { static_cast<UModInstance&>(Object)." << Method
		         << "(); }});\n\t\t}\n";
	}
	Adapters << "\t}\n};\n} // namespace Mod::Native\n\n";
	Header << Adapters.str() << Bodies.str() << Operations.str();
	GeneratedFile::WriteSource(Include / "GameNativeSDK.h", Header.str());
	for (const auto& Resource : GetDevelopmentEditorResources())
	{
		if (Resource.RelativePath.starts_with(ResourcePrefix))
		{
			Mod::BuildTool::File::WriteFileAtomically(Include / Resource.RelativePath.substr(ResourcePrefix.size()),
			                                          {reinterpret_cast<const char*>(Resource.Bytes), Resource.Size});
		}
	}
}
void DescribeNativeSDK(const SDKRequest& Request, Json& Result)
{
	if (Request.HasWasmAuthoring())
	{
		const auto& Protocol = Request.Contract.at("wasm");
		Result["Wasm"]["protocol"] = {{"target", Protocol.at("target")},
		                              {"abiVersion", Protocol.at("version")},
		                              {"module", Protocol.at("module")}};
		Result["Wasm"]["headers"] = "Native/Include/SDK/Public";
		if (Request.Publication == SDKPublication::AuthorRelease)
		{
			Result["Wasm"]["toolchain"] = "Resources/Toolchains/Wasm";
		}
	}
}

void WriteNativeAuthoringFiles(const SDKRequest& Request, const fs::path& Bundle)
{
	using Mod::BuildTool::Path;
	// Host bridge headers belong to GameExport's UE include tree. Only the
	// generated guest projection is visible on the WASM compiler include path.
	if (Request.HasWasmAuthoring())
	{
		WriteNativeSDK(Request, Bundle / "Native");
		const auto Include = Bundle / "Native/Include/SDK/Public";
		for (const auto* File :
		     {"GameNativeSDK.h", "ModWasmABI.h", "ModWasmTypes.json", "ModNativeSDK.h", "ModArchive.h", "ModService.h",
		      "ModAsset.h", "ModInstance.h", "ModReflection.h", "UObject.h"})
		{
			const auto Output = Path::FileSystemPath(Include / File);
			if (!fs::is_regular_file(Output) || !fs::file_size(Output))
			{
				throw std::runtime_error("Missing generated WASM SDK resource: " + Path::PathToUtf8(Output));
			}
		}
	}
}

void WriteNativeSettings(const SDKRequest& Request, Json& Data)
{
	if (Request.HasWasmAuthoring())
	{
		Data["wasm"] = Request.Contract.at("wasm");
	}
}
} // namespace Mod::SDKTool
