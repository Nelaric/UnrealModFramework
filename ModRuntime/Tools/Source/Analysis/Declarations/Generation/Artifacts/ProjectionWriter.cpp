// Copyright (c) 2026 Nelaric Contributors
#include "ProjectionWriter.h"

#include "Execution/WorkflowPlan.h"
#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/Artifacts/CppSignature.h"
#include "Analysis/Declarations/Generation/Artifacts/GenerationPaths.h"
#include "Analysis/Declarations/Generation/Artifacts/LifecycleExport.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"
#include "Analysis/Declarations/Generation/TypeIdentity.h"
#include "Common/Hash/Hash.h"
#include "Analysis/Declarations/Metadata/MetadataField.h"
#include "Analysis/Declarations/Metadata/MetadataValue.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

Json ProjectionWriter::TypeJson(const GenerationModel& Model, const APIType& Type)
{
	if (Type.Kind == APIType::EKind::Object)
	{
		return {{"kind", "ObjectView"},
		        {"typeId", Model.Types.at(Type.Object).Identity.Id},
		        {"readOnly", Type.bConst},
		        {"ownership", "Weak"},
		        {"null", "ErrorIfNull"}};
	}
	if (Type.Kind == APIType::EKind::ObjectInput)
	{
		return {{"kind", "ObjectInput"}, {"cppType", Type.Public}, {"ownership", "Borrowed"}};
	}
	if (Type.Kind == APIType::EKind::StringInput)
	{
		return {{"kind", "StringInput"}, {"cppType", "FString"}, {"encoding", "UTF-8"}};
	}
	return {{"kind", Type.Kind == APIType::EKind::Void ? "Void" : "Scalar"}, {"cppType", Type.Public}};
}

Json ProjectionWriter::APIJson(const GenerationModel& Model, const APIExport& API)
{
	Json Metadata = Json::object();
	for (const auto& Field : API.Macro.Fields)
	{
		if (Field.Value.Kind == MetadataValue::EKind::List)
		{
			Json Values = Json::array();
			for (const auto& Item : Field.Value.Items)
			{
				Values.push_back(Item.Text);
			}
			Metadata[Field.Name] = Values;
		}
		else
		{
			Metadata[Field.Name] = Field.Value.Text;
		}
	}
	Json Params = Json::array();
	for (const auto& Param : API.Parameters)
	{
		Params.push_back(TypeJson(Model, Param.Type));
	}
	const Json Signature{{"name", API.ExportName},
	                     {"const", API.bConst},
	                     {"parameters", Params},
	                     {"returns", TypeJson(Model, API.Return)}};
	Json Policy{{"scope", API.Scope}, {"thread", "GameThread"}, {"permissions", API.Permissions}};
	if (API.bFullViewMember)
	{
		Policy["fullViewMember"] = true;
	}
	return {{"kind", "API"},
	        {"metadata", Metadata},
	        {"exportId", API.Id},
	        {"exportVersion", API.Version},
	        {"ownerTypeId", Model.Types.at(API.Owner).Identity.Id},
	        {"signature", Signature},
	        {"policy", Policy},
	        {"sourceSignatureHash", BuildTool::Hash::HashBytes(API.SourceSignature)},
	        {"signatureHash", BuildTool::Hash::HashBytes(Signature.dump())},
	        {"projectionHash", BuildTool::Hash::HashBytes(Signature.dump() + ":UObjectAPIProjection1")},
	        {"policyHash", BuildTool::Hash::HashBytes(Policy.dump())}};
}

Json ProjectionWriter::DescribeTypes(GenerationModel& Model)
{
	std::vector<decltype(Model.Types)::iterator> Entries;
	for (auto Entry = Model.Types.begin(); Entry != Model.Types.end(); ++Entry)
	{
		Entries.push_back(Entry);
	}
	auto Descriptions = Tools::CollectTasks(
	    Entries.size(), Tools::TaskResource::CPU,
	    [&](std::size_t Position)
	    {
		    const auto& [Name, Type] = *Entries[Position];
		    Json Members = Json::array();
		    std::set<std::string> Shapes;
		    for (auto Index : Type.APIs)
		    {
			    const auto& API = Model.APIs[Index];
			    std::string Shape =
			        API.ExportName + "(" + CppSignature::Parameters(API) + ")" + (API.bConst ? " const" : "");
			    if (!Shapes.insert(Shape).second)
			    {
				    throw std::runtime_error(API.NameLocation + ": error: projected overload collision: " + Name +
				                             "::" + Shape);
			    }
			    auto Member = APIJson(Model, API);
			    Member.erase("metadata");
			    Members.push_back(std::move(Member));
		    }
		    Json TypeContract{{"typeId", Type.Identity.Id},
		                      {"scope", Type.Identity.Scope},
		                      {"apis", Members},
		                      {"projectionVersion", 0}};
		    if (Type.bFullView)
		    {
			    TypeContract["view"] = "Full";
		    }
		    if (Type.bAllowWorldless)
		    {
			    TypeContract["allowWorldless"] = true;
		    }
		    const auto Signature = BuildTool::Hash::HashBytes(TypeContract.dump());
		    TypeContract.erase("apis");
		    TypeContract.erase("projectionVersion");
		    TypeContract["cppName"] = Name;
		    TypeContract["callingTableHash"] = Signature;
		    return TypeContract;
	    });
	for (std::size_t Index = 0; Index < Descriptions.size(); ++Index)
	{
		Entries[Index]->second.Signature = Descriptions[Index].at("callingTableHash").get<std::string>();
	}
	return Json(std::move(Descriptions));
}

SDKContractProjection ProjectionWriter::BuildProjection(GenerationModel& Model)
{
	const auto Types = DescribeTypes(Model);
	SDKContractProjection Projection;
	Json Exports = Json::array();
	for (const auto& API : Model.APIs)
	{
		Exports.push_back(APIJson(Model, API));
		Json Source{{"exportId", API.Id},
		            {"module", API.Module},
		            {"sourceSignature", API.SourceSignature},
		            {"file", GenerationPaths::NormalizeInput(Model.Input, Path::PathToUtf8(API.Macro.File))}};
		if (API.Blueprint)
		{
			Source["class"] = Model.Types.at(API.Owner).BlueprintClass;
			Source["function"] = API.Name;
		}
		else
		{
			Source["line"] = API.Macro.Line;
			Source["column"] = API.Macro.Column;
		}
		Projection.Sources.push_back(std::move(Source));
	}
	Projection.Contract = Json{{"schemaVersion", 0},
	                           {"projectionVersion", 0},
	                           {"objectReturnPolicy", "ErrorIfNull"},
	                           {"types", Types},
	                           {"exports", Exports}};
	if (!Model.LifecycleSource.empty())
	{
		Projection.LifecycleExport = LifecycleExport::ExportLifecycleDeclarations(Model.LifecycleSource);
		Projection.Lifecycle = {{"schemaVersion", 0},
		                        {"module", "ModLoader"},
		                        {"resource", LifecycleExport::LifecyclePath},
		                        {"resourceHash", BuildTool::Hash::HashBytes(Projection.LifecycleExport)}};
		Projection.Contract["modLifecycle"] = Projection.Lifecycle;
		Projection.Contract["blueprintBehaviorVersion"] = 0;
	}
	if (!Model.Extensions.empty())
	{
		auto& Extensions = Projection.Contract["extensions"] = Json::array();
		for (auto& [Id, Entry] : Model.Extensions)
		{
			if (Entry.PayloadKind == "Object")
			{
				const auto View = std::ranges::find_if(Model.Types,
				                                       [&](const auto& Item) {
					                                       return Item.second.Identity.Id == Entry.PayloadTypeId &&
					                                              Item.second.Identity.Scope == "World";
				                                       });
				if (View == Model.Types.end())
				{
					throw std::runtime_error(Entry.Location + ": object payload has no generated World view.");
				}
				Entry.PayloadViewSignature = View->second.Signature;
			}
			auto Descriptor = Entry.Describe();
			Descriptor["signatureHash"] = Entry.Signature();
			Extensions.push_back(std::move(Descriptor));
			Projection.Sources.push_back(
			    {{"exportId", Id},
			     {"module", Entry.Module},
			     {"sourceSignature", Entry.SourceSignature},
			     {"file", GenerationPaths::NormalizeInput(Model.Input, Path::PathToUtf8(Entry.Macro.File))},
			     {"line", Entry.Macro.Line},
			     {"column", Entry.Macro.Column}});
		}
	}
	Json Compatibility = Projection.Contract;
	for (auto& API : Compatibility["exports"])
	{
		API.erase("metadata");
	}
	Projection.ContractHash = BuildTool::Hash::HashBytes(Compatibility.dump());
	Projection.ProjectionHash =
	    BuildTool::Hash::HashBytes(Types.dump() + "UObjectAPIProjection0:ContextHandlesV0" +
	                               (Projection.Lifecycle.is_null() ? "" : Projection.Lifecycle.dump()) +
	                               (Model.Extensions.empty() ? "" : Projection.Contract["extensions"].dump()));
	return Projection;
}
} // namespace Mod::HeaderTool
