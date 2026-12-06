// Copyright (c) 2026 Nelaric Contributors
#include "BlueprintBehaviorWriter.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"

#include "ModSDKTool/src/Generation/BehaviorStages.h"
#include "ModSDKTool/src/Generation/CppLiteral.h"
#include "ModSDKTool/src/Generation/GeneratedFile.h"
#include "ModSDKTool/src/Generation/TypedMethodWriter.h"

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

std::string ClassName(const std::string& NativeName, const FBehavior& Behavior, bool bStandalone)
{
	PortableNames::Identifier(NativeName);
	return bStandalone ? "U" + Behavior.PublicHeader.substr(0, Behavior.PublicHeader.size() - 2) + "ModBehavior"
	                   : "UModBehavior_" + NativeName;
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

void WriteAcquisition(std::ostringstream& Header, std::ostringstream& Source, const FBehavior& Behavior,
                      const std::string& DisplayName, const std::string& Name, const std::string& APIMacro)
{
	const auto Id = CppLiteral::Literal(Behavior.TypeId);
	if (!Behavior.ViewSignature.empty() || Behavior.bPlayerProvider)
	{
		Header << "\t" << CppLiteral::LineDoc << " Finds a game-authorized target in the Mod's World.\n"
		       << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|Behavior\", meta = (DefaultToSelf = \"Owner\"))\n"
		       << "\tstatic " << APIMacro << " " << Name << "* Find" << DisplayName
		       << "(UObject* Owner, FName Alias);\n\n";
		Source << "\n"
		       << Name << "* " << Name << "::Find" << DisplayName << "(UObject* Owner, FName Alias)\n{\n"
		       << "\treturn Cast<" << Name << ">(FindBoundBehavior(StaticClass(), Owner, Alias, FName(TEXT(" << Id
		       << ")), " << (Behavior.bPlayerProvider ? "true" : "false") << "));\n}\n";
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
		       << "\tif (!IsInGameThread() || !IsValid(Mod) || Payload.ViewId != FName(TEXT(" << Id
		       << "))) { return nullptr; }\n"
		       << "\treturn Cast<" << Name
		       << ">(MakeBoundBehavior(StaticClass(), *Mod, Payload.Context, Payload.Object, true));\n}\n";
	}
}
} // namespace

void WriteBlueprintBehaviors(const Json& Contract, const std::string& Plugin, const std::string& APIMacro,
                             const std::filesystem::path& Module, const WrapperErrors& Errors, bool bGameHost)
{
	const bool bStandalone = Contract.value("blueprintBehaviorVersion", 0) >= 2;
	const bool bMembers = Contract.value("blueprintBehaviorVersion", 0) == 3;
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
			if (Behavior.PublicHeader.empty())
			{
				Behavior.PublicHeader = BehaviorHeaderName(NativeName, false);
			}
			Behavior.Channels.push_back(&Channel);
		}
	}
	if (bMembers)
	{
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
	}
	std::map<std::string, std::string> ViewNames, ViewSignatures;
	for (const auto& [Id, NativeName] : TypeNames)
	{
		ViewNames.emplace(Id, ClassName(NativeName, Classes.at(NativeName), bStandalone));
		ViewSignatures.emplace(Id, Classes.at(NativeName).ViewSignature);
	}
	if (Classes.empty())
	{
		return;
	}

	const auto File = Plugin + "ModBehaviors";
	constexpr auto License = "// Copyright (c) 2026 Nelaric Contributors\n";
	std::ostringstream Aggregate, Source, Implementations, Redirects;
	const std::string RootClass = bStandalone ? "UModBehavior" : "UModInstance";
	const std::string RegisterMethod = bStandalone ? "RegisterBehavior" : "OnModRegister";
	const auto ScriptPrefix = "/Script/" + Mod::BuildTool::Path::PathToUtf8(Module.filename()) + ".";
	Redirects << "[CoreRedirects]\n";
	Aggregate << License << "/** @file " << File << ".h */\n#pragma once\n\n";
	if (!bMembers)
	{
		Aggregate << (bStandalone ? "#include \"ModBehavior.h\"\n" : "#include \"ModInstance.h\"\n") << "#include \""
		          << Plugin << "API.h\"\n#include \"" << File << ".generated.h\"\n\n";
	}
	Source << License << "#include \"" << File << ".h\"\n\n#include \"ModExtensionLibrary.h\"\n";
	if (bMembers)
	{
		Source << "#include \"GameExportInternal.h\"\n";
	}
	std::map<std::string, bool> Visited;
	std::set<std::string> Names;
	std::set<std::string> PublicHeaders{PortableNames::Fold(Plugin + "API.h"), PortableNames::Fold(File + ".h")};
	if (bMembers)
	{
		PublicHeaders.insert({"modbehavior.h", "modextensionlibrary.h", "modinstance.h", "modinstancesubsystem.h"});
	}
	const auto HeaderName = [&](const FBehavior& Behavior)
	{
		// The host's game headers and reflected SDK headers share a UHT manifest.
		return bGameHost && bMembers ? Plugin + "Behavior_" + Behavior.PublicHeader : Behavior.PublicHeader;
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
		const auto Name = ClassName(NativeName, Behavior, bStandalone);
		if (!Names.insert(PortableNames::Fold(Name)).second)
		{
			throw std::runtime_error("Colliding Blueprint behavior class: " + Name);
		}
		const auto PublicHeader = HeaderName(Behavior);
		if (!PublicHeaders.insert(PortableNames::Fold(PublicHeader)).second)
		{
			throw std::runtime_error("Colliding Blueprint behavior header: " + PublicHeader);
		}
		std::ostringstream TypeHeader, Framework;
		auto& Header = bMembers ? TypeHeader : Aggregate;
		if (bMembers)
		{
			Aggregate << "#include " << CppLiteral::Literal(PublicHeader) << "\n";
			Header << License << "/** @file " << PublicHeader << " */\n#pragma once\n\n"
			       << "#include "
			       << CppLiteral::Literal(bRoot ? "ModBehavior.h" : HeaderName(Classes.at(Behavior.Base))) << "\n";
			if (bRoot)
			{
				Header << "#include \"" << Plugin << "API.h\"\n";
			}
			Header << "#include "
			       << CppLiteral::Literal(PublicHeader.substr(0, PublicHeader.size() - 2) + ".generated.h") << "\n\n";
			std::set<std::string> References;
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
		}
		else
		{
			GeneratedFile::WriteSource(Module / "Public" / PublicHeader,
			                           std::string(License) + "#pragma once\n\n#include \"" + File + ".h\"\n");
		}
		const auto OldPath = ScriptPrefix + "ModBehavior_" + NativeName;
		const auto NewPath = ScriptPrefix + Name.substr(1);
		if (bStandalone)
		{
			Redirects << "+ClassRedirects=(OldName=\"" << OldPath << "\",NewName=\"" << NewPath << "\")\n";
		}
		const auto DisplayName =
		    bStandalone ? Behavior.PublicHeader.substr(0, Behavior.PublicHeader.size() - 2) : NativeName;
		Header << CppLiteral::LineDoc << " Mod-owned behavior for the public " << NativeName << " projection.\n"
		       << "UCLASS(" << (bMembers ? "" : "Abstract, ")
		       << "BlueprintType, Blueprintable, MinimalAPI, meta = (ModBehavior, DisplayName = "
		       << CppLiteral::Literal(DisplayName + " Mod Behavior") << "))\n"
		       << "class " << Name << " : public "
		       << (bRoot ? RootClass : ClassName(Behavior.Base, Classes.at(Behavior.Base), bStandalone))
		       << "\n{\n\tGENERATED_BODY()\n";
		if (bMembers)
		{
			Header << "\npublic:\n";
			WriteAcquisition(Header, Source, Behavior, DisplayName, Name, APIMacro);
			for (const auto& API : Behavior.APIs)
			{
				TypedMethodWriter::WriteTypedMethod(Header, Source, API, ViewNames, "", "E" + Plugin + "CallOutcome",
				                                    Name, APIMacro, Plugin, Errors, &ViewSignatures);
			}
		}
		else if (!Behavior.ViewSignature.empty())
		{
			Header << "\npublic:\n\t" << CppLiteral::LineDoc
			       << " Returns the source available during a behavior callback.\n"
			       << "\tUFUNCTION(BlueprintPure, Category = \"Mod|Behavior\", meta = (DisplayName = "
			       << CppLiteral::Literal("Get " + NativeName + " Source") << "))\n"
			       << "\t" << APIMacro << " bool GetModBehaviorSource_" << NativeName << "(" << Behavior.View
			       << "& Source);\n";
			Source << "\nbool " << Name << "::GetModBehaviorSource_" << NativeName << "(" << Behavior.View
			       << "& Source)\n{\n\tSource = {};\n\tFModPayloadObject View;\n"
			       << "\tif (!UModExtensionLibrary::GetModBehaviorSource(*this, FName(TEXT("
			       << CppLiteral::Literal(Behavior.TypeId) << ")), TEXT(" << CppLiteral::Literal(Behavior.ViewSignature)
			       << "), View) || U" << Plugin << "Library::ConnectHost(&UModInstance::ResolveHostAPI) != 0)\n"
			       << "\t{\n\t\treturn false;\n\t}\n\tSource = " << Behavior.View
			       << "::FromNative(View.Context, View.Object);\n\treturn true;\n}\n";
		}
		auto& Internal = bMembers ? Framework : Header;
		Internal << "\nprotected:\n"
		         << (bRoot ? "\tvirtual " : "\t") << "FName GetModBehaviorSourceType() const"
		         << (bRoot ? "" : " override") << "\n\t{\n\t\treturn "
		         << (bRoot ? "NAME_None" : "FName(TEXT(" + CppLiteral::Literal(Behavior.TypeId) + "))") << ";\n\t}\n";
		if (!Behavior.Channels.empty())
		{
			Internal << "\tvirtual " << APIMacro << " void " << RegisterMethod << "() override;\n";
			if (bStandalone && !bMembers)
			{
				Header << "\npublic:\n";
			}
			Source << "\nvoid " << Name << "::" << RegisterMethod << "()\n{\n\tSuper::" << RegisterMethod << "();\n";
			for (const Json* Channel : Behavior.Channels)
			{
				const auto Id = CppLiteral::Literal(JsonDocument::Text(*Channel, "id"));
				const auto Signature = CppLiteral::Literal(JsonDocument::Text(*Channel, "signatureHash"));
				for (const auto& [Method, Stage] : BehaviorStages(*Channel))
				{
					const auto Dispatch = bStandalone ? "Execute" + Method : Method;
					Header << "\n\t" << CppLiteral::LineDoc << " Receives the published " << Stage << " callback.\n"
					       << "\tUFUNCTION("
					       << (bStandalone ? "BlueprintNativeEvent, BlueprintCallable" : "BlueprintImplementableEvent")
					       << ", Category = \"Mod|" << (Stage == "Event" ? "Event" : "Hook")
					       << "\", meta = (DisplayName = " << CppLiteral::Literal(Method) << "))\n\t";
					if (bStandalone)
					{
						Header << APIMacro << " void " << Dispatch << "();\n"
						       << "\tvirtual " << APIMacro << " void " << Dispatch << "_Implementation();\n"
						       << "\tvirtual " << APIMacro << " void " << Method << "();\n";
						Implementations << "\nvoid " << Name << "::" << Dispatch << "_Implementation()\n{\n\t" << Method
						                << "();\n}\n"
						                << "\nvoid " << Name << "::" << Method << "()\n{\n}\n";
						Redirects << "+FunctionRedirects=(OldName=\"" << OldPath << "." << Method << "\",NewName=\""
						          << NewPath << "." << Dispatch << "\")\n";
					}
					else
					{
						Header << "void " << Method << "();\n";
					}
					if (bMembers && Stage == "Event")
					{
						Header << "\t" << CppLiteral::LineDoc << " Subscribes to the exported Event on this behavior.\n"
						       << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|Event\")\n"
						       << "\t" << APIMacro << " int32 Bind" << Method
						       << "(const FModBehaviorEvent& Callback, FModExtensionToken& Token);\n";
						Implementations << "\nint32 " << Name << "::Bind" << Method
						                << "(const FModBehaviorEvent& Callback, FModExtensionToken& Token)\n{\n"
						                << "\treturn BindBehaviorEvent(FName(TEXT(" << Id << ")), TEXT(" << Signature
						                << "), GetModBehaviorSourceType(), Callback, Token);\n}\n";
					}
					Source << "\tif (GetClass()->IsFunctionImplementedInScript(FName(TEXT("
					       << CppLiteral::Literal(Dispatch) << "))))\n\t{\n"
					       << "\t\tUModExtensionLibrary::RegisterModBehavior(*this, FName(TEXT(" << Id << ")), TEXT("
					       << Signature << "), FName(TEXT(" << CppLiteral::Literal(Dispatch)
					       << ")), EModExtensionStage::" << Stage << ", GetModBehaviorSourceType());\n\t}\n";
				}
			}
			Source << "}\n";
		}
		Header << Framework.str() << "};\n\n";
		if (bMembers)
		{
			GeneratedFile::WriteSource(Module / "Public" / PublicHeader, TypeHeader.str());
		}
		Visit->second = true;
	};
	for (const auto& [NativeName, Behavior] : Classes)
	{
		Write(Write, NativeName);
	}
	GeneratedFile::WriteSource(Module / "Public" / (File + ".h"), Aggregate.str());
	GeneratedFile::WriteSource(Module / "Private" / (File + ".cpp"), Source.str() + Implementations.str());
	if (bStandalone)
	{
		Mod::BuildTool::File::WriteFileAtomically(
		    Module.parent_path().parent_path() / "Config" / ("Default" + Plugin + ".ini"), Redirects.str());
	}
}
} // namespace Mod::SDKTool
