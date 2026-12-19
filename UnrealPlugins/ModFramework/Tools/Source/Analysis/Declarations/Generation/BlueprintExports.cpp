// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintExports.cpp
 * @brief Merges saved Blueprint declarations and host content catalogs.
 */
#include "BlueprintExports.h"

#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Generation/ExportNameRules.h"
#include "Analysis/Declarations/Generation/GenerationFields.h"
#include "Common/Hash/Hash.h"
#include "Analysis/Declarations/Metadata/MetadataName.h"
#include "Analysis/Declarations/Metadata/Validator.h"

#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <utility>

namespace Mod::HeaderTool::BlueprintExports
{
namespace
{
using Json = nlohmann::json;

APIType Scalar(const std::string& Property)
{
	static const std::map<std::string, std::string> Types{
	    {"BoolProperty", "bool"},   {"ByteProperty", "uint8"},  {"IntProperty", "int32"},
	    {"Int64Property", "int64"}, {"FloatProperty", "float"}, {"DoubleProperty", "double"},
	};
	const auto It = Types.find(Property);
	if (It == Types.end())
	{
		throw std::runtime_error("Unsupported Blueprint property: " + Property);
	}
	APIType Type;
	Type.Kind = APIType::EKind::Scalar;
	Type.Cpp = Type.Public = It->second;
	return Type;
}

bool IsGuid(const std::string& Text)
{
	return Text.size() == 32 && Text != std::string(32, '0') &&
	       Text.find_first_not_of("0123456789abcdef") == std::string::npos;
}

APIExport ReadAPI(const Json& Record, const ResolvedType& Type, const std::string& Source, const fs::path& Asset,
                  std::size_t Index, std::set<std::string>& Guids)
{
	APIExport Result;
	Result.Module = Type.Module;
	Result.Owner = Type.Identity.CppName;
	Result.Name = GenerationFields::Required(Record, "function");
	Result.ExportName = GenerationFields::Required(Record, "name");
	Result.Version = GenerationFields::Required(Record, "version");
	Result.Scope = Type.Identity.Scope;
	Result.NameLocation = Source + ":" + Result.Name;
	Result.Macro.File = Asset;
	Result.Return.Cpp = Result.Return.Public = "void";
	Result.Permissions = Record.at("permissions").get<std::vector<std::string>>();
	std::sort(Result.Permissions.begin(), Result.Permissions.end());
	const auto Guid = ExportNameRules::Fold(GenerationFields::Required(Record, "guid"));
	if (!Record.at("parameters").is_array() || !IsGuid(Guid) || !Guids.insert(Guid).second ||
	    !Validator::IsVersion(Result.Version) || !MetadataName::IsCompatibleFunctionName(Result.ExportName) ||
	    Result.ExportName == "Binding" || Result.ExportName == "FModRuntimeObject" ||
	    !Result.Name.starts_with("ModAPI_"))
	{
		throw std::runtime_error(Result.NameLocation + ": invalid Blueprint API identity or public name.");
	}
	Result.Id = "api/" + Type.Identity.Id + "/" + Guid;
	Result.Symbol = "A_" + BuildTool::Hash::HashBytes(Result.Id).substr(0, 16);
	Result.Blueprint.emplace();
	Result.Blueprint->Index = Index;
	std::set<std::string> ParameterNames;
	for (const auto& Value : Record.at("parameters"))
	{
		BlueprintParameter Parameter{GenerationFields::Required(Value, "name"),
		                             GenerationFields::Required(Value, "propertyClass"),
		                             GenerationFields::Required(Value, "role")};
		if (!ParameterNames.insert(ExportNameRules::Fold(Parameter.Name)).second ||
		    Result.Return.Kind != APIType::EKind::Void)
		{
			throw std::runtime_error(Result.NameLocation + ": unexpected Blueprint parameter list.");
		}
		auto ParameterType = Scalar(Parameter.PropertyClass);
		if (Parameter.Role == "Input")
		{
			Result.Parameters.push_back({"Arg" + std::to_string(Result.Parameters.size()), std::move(ParameterType)});
		}
		else if (Parameter.Role == "Output" || Parameter.Role == "Return")
		{
			Result.Return = std::move(ParameterType);
		}
		else
		{
			throw std::runtime_error(Result.NameLocation + ": unexpected Blueprint parameter direction.");
		}
		Result.Blueprint->Parameters.push_back(std::move(Parameter));
	}
	Json ParameterTypes = Json::array();
	for (const auto& Parameter : Result.Parameters)
	{
		ParameterTypes.push_back(Parameter.Type.Public);
	}
	Result.SourceSignature =
	    Json{{"kind", "Blueprint"}, {"inputs", ParameterTypes}, {"result", Result.Return.Public}}.dump();
	return Result;
}
} // namespace

void Merge(GenerationModel& Model, const fs::path& Snapshot)
{
	if (Snapshot.empty())
	{
		return;
	}
	const auto File = fs::canonical(Snapshot);
	auto Document = Json::parse(TextFile::ReadTextFile(File));
	if (!Document.is_object() || Document.value("format", "") != "UMF.BlueprintExports" ||
	    !Document.contains("schemaVersion") || !Document.at("schemaVersion").is_number_integer() ||
	    Document.at("schemaVersion") != 0 || !Document.at("types").is_array() || !Document.at("inputs").is_array())
	{
		throw std::runtime_error("Expected a UMF.BlueprintExports v0 snapshot.");
	}
	Model.Dependencies.insert(File);
	if (auto SnapshotContent = Document.find("hostContentContract"); SnapshotContent != Document.end())
	{
		if (!SnapshotContent->is_object())
		{
			throw std::runtime_error("Expected an object for the host content snapshot.");
		}
		Model.HostContentContract = std::move(*SnapshotContent);
	}
	for (const auto& Input : Document.at("inputs"))
	{
		Model.Dependencies.insert(fs::canonical(Path::PathFromUtf8(Input.get<std::string>())));
	}
	std::set<std::string> Ids, TypeIds, ClassPaths, Guids;
	for (const auto& API : Model.APIs)
	{
		Ids.insert(API.Id);
	}
	for (const auto& [Identity, Owner] : Model.IdentityOwners)
	{
		TypeIds.insert(Identity);
	}
	for (const auto& Record : Document.at("types"))
	{
		const auto Source = GenerationFields::Required(Record, "asset");
		ResolvedType Type;
		Type.Identity.Id = ExportNameRules::Fold(GenerationFields::Required(Record, "typeId"));
		Type.Identity.Scope = "World";
		Type.Module = GenerationFields::Required(Record, "module");
		Type.BlueprintClass = GenerationFields::Required(Record, "class");
		if (Record.contains("superclasses"))
		{
			Type.BlueprintSuperclasses = Record.at("superclasses").get<std::vector<std::string>>();
		}
		const auto HasModule = [&](const std::string& Name)
		{ return std::ranges::any_of(Model.Input.Modules, [&](const auto& Module) { return Module.Name == Name; }); };
		if (Model.Input.BlueprintBindingModule)
		{
			const auto& Binding = *Model.Input.BlueprintBindingModule;
			if (!HasModule(Binding.Name))
			{
				Model.Input.Modules.push_back(Binding);
				Model.Input.PathRoots.emplace("Module_" + Binding.Name, Binding.Root);
				Model.ContextMacros.try_emplace(Binding.Name);
			}
			Type.Module = Binding.Name;
		}
		if (!TypeIds.insert(Type.Identity.Id).second || !ClassPaths.insert(Type.BlueprintClass).second ||
		    Type.Identity.Id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.-") != std::string::npos ||
		    !Type.BlueprintClass.starts_with("/") || !Type.BlueprintClass.ends_with("_C") || !HasModule(Type.Module))
		{
			throw std::runtime_error(Source + ": invalid or duplicate Blueprint type, class or host module.");
		}
		const auto Asset = fs::canonical(Path::PathFromUtf8(GenerationFields::Required(Record, "file")));
		Model.Dependencies.insert(Asset);
		Type.Symbol = "T_" + BuildTool::Hash::HashBytes(Type.Identity.Id).substr(0, 16);
		Type.Identity.CppName = "Mod::Generated::FBlueprint_" + Type.Symbol;
		if (!Record.at("apis").is_array() || (Record.contains("extensions") && !Record.at("extensions").is_array()))
		{
			throw std::runtime_error(Source + ": expected arrays of Blueprint declarations.");
		}
		for (const auto& Item : Record.value("extensions", Json::array()))
		{
			Extension Entry;
			const auto Guid = ExportNameRules::Fold(GenerationFields::Required(Item, "guid"));
			Entry.bHook = Item.at("hook").get<bool>();
			Entry.bQueued = !Entry.bHook && Item.value("queued", false);
			Entry.bImmediateUnsubscribe = !Entry.bHook && Item.value("immediateUnsubscribe", false);
			if (Item.contains("objectPath"))
			{
				Entry.PayloadKind = "Object";
				Entry.PayloadPath = GenerationFields::Required(Item, "objectPath");
				Entry.PayloadTypeId = GenerationFields::Required(Item, "objectViewId");
			}
			else if (Item.contains("structPath"))
			{
				Entry.PayloadKind = "Struct";
				Entry.PayloadPath = GenerationFields::Required(Item, "structPath");
				Entry.PayloadLayout = GenerationFields::Required(Item, "structShape");
			}
			else
			{
				Entry.Scalar = Scalar(Item.value("scalarProperty", "FloatProperty")).Public;
			}
			Entry.Id = std::string(Entry.bHook ? "hook/" : "event/") + Guid;
			Entry.Module = Type.Module;
			Entry.Owner = Type.Identity.CppName;
			Entry.BlueprintClass = Type.BlueprintClass;
			Entry.Name = GenerationFields::Required(Item, "name");
			Entry.Version = GenerationFields::Required(Item, "version");
			Entry.Permission = Item.at("permission").get<std::string>();
			Entry.Location = Source + ":" + Entry.Name;
			Entry.Macro.File = Asset;
			Entry.bAuthorityOnly = Item.at("authorityOnly").get<bool>();
			const auto& PayloadType = Entry.PayloadKind.empty() ? Entry.Scalar : Entry.PayloadPath;
			Entry.SourceSignature = "Blueprint:" + (Entry.bHook ? PayloadType : "void") + "(" + PayloadType + ")";
			if (!IsGuid(Guid) || !Guids.insert(Guid).second || !Validator::IsVersion(Entry.Version))
			{
				throw std::runtime_error(Entry.Location + ": invalid or duplicate extension identity.");
			}
			if (Entry.bHook)
			{
				Entry.Input = GenerationFields::Required(Item, "input");
				Entry.Output = GenerationFields::Required(Item, "output");
				Entry.OutputRole = GenerationFields::Required(Item, "outputRole");
				Entry.bPre = Item.at("pre").get<bool>();
				Entry.bPost = Item.at("post").get<bool>();
				Entry.bOn = Item.value("on", false);
				const auto Operations = Item.at("operations").get<int>();
				if (Operations < 0 || Operations > 31 || (!Entry.bPre && !Entry.bPost && !Entry.bOn) ||
				    (!Entry.bPre && (Operations & 3)) || (!Entry.bPost && (Operations & 4)) ||
				    (!Entry.bOn && (Operations & 24)) || (Entry.OutputRole != "Return" && Entry.OutputRole != "Output"))
				{
					throw std::runtime_error(Entry.Location + ": invalid Hook policy or signature.");
				}
				Entry.Operations = static_cast<std::uint8_t>(Operations);
			}
			AddExtension(Model, std::move(Entry));
		}
		for (const auto& Entry : Record.at("apis"))
		{
			auto Api = ReadAPI(Entry, Type, Source, Asset, Type.APIs.size(), Guids);
			if (!Ids.insert(Api.Id).second || !Type.MethodNames.insert(ExportNameRules::Fold(Api.ExportName)).second)
			{
				throw std::runtime_error(Api.NameLocation + ": duplicate Blueprint API identity or public name.");
			}
			Type.APIs.push_back(Model.APIs.size());
			Model.APIs.push_back(std::move(Api));
		}
		if (Type.APIs.empty() && (!Record.contains("extensions") || Record.at("extensions").empty()))
		{
			continue;
		}
		const auto Key = Type.Identity.CppName;
		if (!Model.Types.emplace(Key, std::move(Type)).second)
		{
			throw std::runtime_error(Source + ": generated Blueprint type collides with a C++ type.");
		}
	}
}
} // namespace Mod::HeaderTool::BlueprintExports
