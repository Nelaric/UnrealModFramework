// Copyright (c) 2026 Nelaric Contributors
#include "BlueprintBehaviorWriter.h"

#include "ModSDKTool/src/Generation/BehaviorStages.h"
#include "ModSDKTool/src/Generation/CppLiteral.h"
#include "ModSDKTool/src/Generation/GeneratedFile.h"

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
	std::vector<const Json*> Channels;
};

std::string ClassName(const std::string& NativeName)
{
	PortableNames::Identifier(NativeName);
	return "UModBehavior_" + NativeName;
}
} // namespace

void WriteBlueprintBehaviors(const Json& Contract, const std::string& Plugin, const std::string& APIMacro,
                             const std::filesystem::path& Module)
{
	std::map<std::string, FBehavior> Classes;
	for (const auto& Type : Contract.at("types"))
	{
		const auto NativeName = JsonDocument::Text(Type, "nativeClass");
		FBehavior Behavior;
		Behavior.TypeId = JsonDocument::Text(Type, "id");
		Behavior.View = JsonDocument::Text(Type, "cppName");
		Behavior.ViewSignature = Type.value("serviceSignature", "");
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
			Classes[JsonDocument::Text(Channel, "nativeClass")].Channels.push_back(&Channel);
		}
	}
	if (Classes.empty())
	{
		return;
	}

	const auto File = Plugin + "ModBehaviors";
	constexpr auto License = "// Copyright (c) 2026 Nelaric Contributors\n";
	std::ostringstream Header, Source;
	Header << License << "/** @file " << File << ".h */\n#pragma once\n\n"
	       << "#include \"ModInstance.h\"\n#include \"" << Plugin << "API.h\"\n#include \"" << File
	       << ".generated.h\"\n\n";
	Source << License << "#include \"" << File << ".h\"\n\n#include \"ModExtensionLibrary.h\"\n";
	std::map<std::string, bool> Visited;
	std::set<std::string> Names;
	std::set<std::string> PublicHeaders{PortableNames::Fold(Plugin + "API.h"), PortableNames::Fold(File + ".h")};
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
		const auto Name = ClassName(NativeName);
		if (!Names.insert(PortableNames::Fold(Name)).second)
		{
			throw std::runtime_error("Colliding Blueprint behavior class: " + Name);
		}
		const auto PublicHeader =
		    Behavior.PublicHeader.empty() ? BehaviorHeaderName(NativeName, false) : Behavior.PublicHeader;
		if (!PublicHeaders.insert(PortableNames::Fold(PublicHeader)).second)
		{
			throw std::runtime_error("Colliding Blueprint behavior header: " + PublicHeader);
		}
		GeneratedFile::WriteSource(Module / "Public" / PublicHeader,
		                           std::string(License) + "#pragma once\n\n#include \"" + File + ".h\"\n");
		Header << CppLiteral::LineDoc << " Mod-owned behavior for the public " << NativeName << " projection.\n"
		       << "UCLASS(Abstract, BlueprintType, Blueprintable, MinimalAPI, meta = (ModBehavior, DisplayName = "
		       << CppLiteral::Literal(NativeName + " Mod Behavior") << "))\n"
		       << "class " << Name << " : public " << (bRoot ? "UModInstance" : ClassName(Behavior.Base))
		       << "\n{\n\tGENERATED_BODY()\n";
		if (!Behavior.ViewSignature.empty())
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
		Header << "\nprotected:\n"
		       << (bRoot ? "\tvirtual " : "\t") << "FName GetModBehaviorSourceType() const"
		       << (bRoot ? "" : " override") << "\n\t{\n\t\treturn "
		       << (bRoot ? "NAME_None" : "FName(TEXT(" + CppLiteral::Literal(Behavior.TypeId) + "))") << ";\n\t}\n";
		if (!Behavior.Channels.empty())
		{
			Header << "\tvirtual " << APIMacro << " void OnModRegister() override;\n";
			Source << "\nvoid " << Name << "::OnModRegister()\n{\n\tSuper::OnModRegister();\n";
			for (const Json* Channel : Behavior.Channels)
			{
				const auto Id = CppLiteral::Literal(JsonDocument::Text(*Channel, "id"));
				const auto Signature = CppLiteral::Literal(JsonDocument::Text(*Channel, "signatureHash"));
				for (const auto& [Method, Stage] : BehaviorStages(*Channel))
				{
					Header << "\n\t" << CppLiteral::LineDoc << " Receives the published " << Stage << " callback.\n"
					       << "\tUFUNCTION(BlueprintImplementableEvent, Category = \"Mod|"
					       << (Stage == "Event" ? "Event" : "Hook")
					       << "\", meta = (DisplayName = " << CppLiteral::Literal(Method) << "))\n\tvoid " << Method
					       << "();\n";
					Source << "\tif (GetClass()->IsFunctionImplementedInScript(FName(TEXT("
					       << CppLiteral::Literal(Method) << "))))\n\t{\n"
					       << "\t\tUModExtensionLibrary::RegisterModBehavior(*this, FName(TEXT(" << Id << ")), TEXT("
					       << Signature << "), FName(TEXT(" << CppLiteral::Literal(Method)
					       << ")), EModExtensionStage::" << Stage << ", GetModBehaviorSourceType());\n\t}\n";
				}
			}
			Source << "}\n";
		}
		Header << "};\n\n";
		Visit->second = true;
	};
	for (const auto& [NativeName, Behavior] : Classes)
	{
		Write(Write, NativeName);
	}
	GeneratedFile::WriteSource(Module / "Public" / (File + ".h"), Header.str());
	GeneratedFile::WriteSource(Module / "Private" / (File + ".cpp"), Source.str());
}
} // namespace Mod::SDKTool
