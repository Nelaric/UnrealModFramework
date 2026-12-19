// Copyright (c) 2026 Nelaric Contributors
/** @file ArtifactRenderer.cpp
 * @brief Renders host outputs and binds the SDK to the host content.
 */
#include "ArtifactRenderer.h"

#include "Execution/WorkflowPlan.h"
#include "Analysis/Declarations/Generation/Abi/NativeABIGenerator.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Generation/Artifacts/GeneratedSource.h"
#include "Analysis/Declarations/Generation/Artifacts/ExtensionWriter.h"
#include "Analysis/Declarations/Generation/Artifacts/HostBridgeWriter.h"
#include "Analysis/Declarations/Generation/Artifacts/LifecycleExport.h"
#include "Analysis/Declarations/Generation/Artifacts/ProjectionWriter.h"
#include "Analysis/Declarations/Generation/Artifacts/SDKViewWriter.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Common/Hash/Hash.h"
#include "Common/HostContentContract.h"
#include "Analysis/Declarations/Metadata/MetadataName.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace Mod::HeaderTool
{
namespace
{
// Move the potentially large snapshot only after all render tasks have
// consumed the model. Bind it to the existing API hash without changing
// the API projection or its platform-independent lifecycle.
void WriteHostContentContract(GenerationModel& Model, GeneratedBatch& Batch, const std::string& ApiContractHash)
{
	if (Model.HostContentContract.is_null())
	{
		return;
	}
	auto Content = std::move(Model.HostContentContract);
	Content["projectName"] = Model.Input.ProjectName;
	Content["apiContractHash"] = ApiContractHash;
	Batch.HostContentDigest = Tools::HostContentDigest(Content);
	Content["hostContentDigest"] = Batch.HostContentDigest;

	auto& Encoded = Batch.Files["Contract/HostContentContract.json"];
	Encoded = Content.dump();
	Encoded.push_back('\n');
	if (Encoded.size() > 256u * 1024u * 1024u)
	{
		throw std::runtime_error("The host content contract exceeds the SDK limit of 256 MiB.");
	}
	auto& Header = Batch.Files["Contract/ModHostContent.h"];
	Header = GeneratedSource::Prologue("ModHostContent.h");
	Header += "#include \"CoreTypes.h\"\n\n"
	          "#define UMF_CONTENT_LINK_WITNESS UMF_ContentContract_";
	Header += Batch.HostContentDigest;
	Header += "\n\n/// Content identity compiled into this host target.\n"
	          "namespace ModContent\n{\n"
	          "/// Lowercase SHA-256 of the shared host contract.\n"
	          "inline constexpr const TCHAR HostContentDigest[] = ";
	Header += GeneratedSource::Wide(Batch.HostContentDigest);
	Header += ";\n} // namespace ModContent\n";
}

std::string NativeIdentifier(std::string_view Source)
{
	std::string Result;
	for (const unsigned char Code : Source)
	{
		Result += std::isalnum(Code) || Code == '_' ? static_cast<char>(Code) : '_';
	}
	if (Result.empty() || std::isdigit(static_cast<unsigned char>(Result.front())))
	{
		Result.insert(Result.begin(), '_');
	}
	return Result;
}

std::string Folded(std::string Value)
{
	std::ranges::transform(Value, Value.begin(), [](unsigned char C) { return static_cast<char>(std::tolower(C)); });
	return Value;
}

std::string NativeClassName(std::string_view Source)
{
	const auto Separator = Source.rfind("::");
	if (Separator != Source.npos)
	{
		Source.remove_prefix(Separator + 2);
	}
	if (Source.size() > 1 && (Source.front() == 'A' || Source.front() == 'U') &&
	    std::isupper(static_cast<unsigned char>(Source[1])))
	{
		Source.remove_prefix(1);
	}
	return "U" + NativeIdentifier(Source);
}

std::map<std::string, std::string> NativeClassNames(const GenerationModel& Model)
{
	std::map<std::string, std::string> Names;
	std::set<std::string> BlueprintOwners;
	for (const auto& [Name, Type] : Model.Types)
	{
		if (Type.BlueprintClass.empty())
		{
			Names.emplace(Name, NativeClassName(Name));
			continue;
		}
		const auto Begin = Type.BlueprintClass.find_last_of("/.") + 1;
		auto AssetName = NativeIdentifier(Type.BlueprintClass.substr(Begin, Type.BlueprintClass.size() - Begin - 2));
		if (!std::isalpha(static_cast<unsigned char>(AssetName.front())) ||
		    !MetadataName::IsCompatibleFunctionName(AssetName))
		{
			AssetName = "BP_" + AssetName;
		}
		Names.emplace(Name, std::move(AssetName));
		BlueprintOwners.insert(Name);
	}
	for (const auto& [Id, Extension] : Model.Extensions)
	{
		if (!Extension.Owner.empty())
		{
			Names.try_emplace(Extension.Owner, NativeClassName(Extension.Owner));
		}
	}
	std::map<std::string, unsigned> Counts;
	std::set<std::string> NativeHeaders;
	for (const auto& [Owner, Name] : Names)
	{
		++Counts[Folded(Name)];
		if (!BlueprintOwners.contains(Owner))
		{
			NativeHeaders.insert(Folded(Name.substr(1)));
		}
	}
	const std::set<std::string> Reserved{
	    "uobject",       "uuobject",      "umodinstance",     "ugamenativesdk",  "umodreflection",
	    "umodarchive",   "umodnativesdk", "umodextensionabi", "modinstance",     "gamenativesdk",
	    "modreflection", "modarchive",    "modnativesdk",     "modextensionabi", "fgameplayer",
	    "fstring",       "fstringview",   "uclass",           "ustruct",         "ufunction",
	    "fproperty",     "staticclass",   "getclass",         "getworld",        "serialize"};
	for (auto& [Owner, Name] : Names)
	{
		const auto Key = Folded(Name);
		if (Counts.at(Key) > 1 || Reserved.contains(Key) || Name.size() > 80 ||
		    (BlueprintOwners.contains(Owner) && NativeHeaders.contains(Key)))
		{
			Name.resize(std::min<std::size_t>(Name.size(), 71));
			Name += "_" + BuildTool::Hash::HashBytes(Owner).substr(0, 8);
		}
	}
	return Names;
}

// Publish one value vocabulary for scripting bindings, reflected calls and implementable service types.
std::string CatalogValue(const Json& Value)
{
	const auto Kind = Value.at("kind").get<std::string>();
	if (Kind == "Void")
		return "void";
	if (Kind == "StringInput")
		return "string";
	if (Kind == "ObjectReference")
		return "object:" + Value.at("typeId").get<std::string>();
	if (Kind == "ObjectInput")
		return "object:" + Value.at("class").get<std::string>();
	if (Kind == "Scalar")
		return Value.at("cppType").get<std::string>();
	throw std::runtime_error("Unknown published value projection: " + Kind);
}

Json MakeCatalog(const Json& SDK)
{
	Json Operations = Json::array(), Interfaces = Json::array();
	for (const auto& Entry : SDK.at("apis"))
	{
		const auto Target = Entry.value("targetTypeId", Entry.value("nativeProviderTypeId", ""));
		Json Inputs = Json::array();
		std::string Result;
		if (Entry.at("shape") == "ObjectGetter")
		{
			Result = "object:" + Entry.at("resultTypeId").get<std::string>();
		}
		else if (Entry.at("shape") == "FloatMethod")
		{
			Inputs.push_back({{"name", "Arg0"}, {"type", "float"}});
			Result = "float";
		}
		else
		{
			for (const auto& Param : Entry.at("parameters"))
			{
				Inputs.push_back({{"name", "Arg" + std::to_string(Inputs.size())}, {"type", CatalogValue(Param)}});
			}
			Result = CatalogValue(Entry.at("result"));
		}
		Json Method = {{"name", Entry.at("name")},
		               {"id", Entry.at("id")},
		               {"signature", Entry.at("operation").at("signatureId")},
		               {"async", false},
		               {"inputs", std::move(Inputs)},
		               {"result", Result}};
		Operations.push_back({{"target", Target},
		                      {"scope", Entry.at("scope")},
		                      {"stage", "API"},
		                      {"permissions", Entry.at("permissions")},
		                      {"method", std::move(Method)}});
	}
	for (const auto& Type : SDK.at("types"))
	{
		if (!Type.contains("serviceSignature"))
		{
			continue;
		}
		Json Methods = Json::array();
		for (const auto& Operation : Operations)
		{
			if (Operation.at("target") == Type.at("id") && Operation.at("scope") == "World")
			{
				Methods.push_back(Operation.at("method"));
			}
		}
		if (!Methods.empty())
		{
			Interfaces.push_back({{"id", Type.at("nativeClass")},
			                      {"typeId", Type.at("id")},
			                      {"scope", "World"},
			                      {"signature", Type.at("serviceSignature")},
			                      {"interface", {{"game", true}, {"types", Json::array()}, {"methods", Methods}}}});
		}
	}
	return {{"version", 1},
	        {"types", SDK.at("types")},
	        {"operations", Operations},
	        {"channels", SDK.value("extensions", Json::array())},
	        {"services", Interfaces}};
}

void WriteNativeAuthoringContract(const GenerationModel& Model, const SDKContractProjection& Projection,
                                  GeneratedBatch& Batch)
{
	const bool bAuthoring = Projection.Contract.contains("extensions") || !Projection.Lifecycle.is_null();
	if (!bAuthoring && Batch.HostContentDigest.empty())
	{
		return;
	}
	auto& Output = Batch.Files;
	auto& Contract = Output.at("Contract/" + Model.Input.ProjectName + ".sdkcontract.json");
	auto SDK = Json::parse(Contract);
	if (!Batch.HostContentDigest.empty())
	{
		SDK["hostContentDigest"] = Batch.HostContentDigest;
	}
	if (!bAuthoring)
	{
		Contract = SDK.dump(2) + '\n';
		return;
	}
	const auto NativeNames = NativeClassNames(Model);
	std::map<std::string, std::string> NativeClassesByPath;
	if (!Projection.Lifecycle.is_null())
	{
		SDK["nativeAuthoringVersion"] = 1;
		SDK["blueprintBehaviorVersion"] = Projection.Contract.at("blueprintBehaviorVersion");
		std::map<std::string, std::string> PlayerProviders;
		for (const auto& [Name, Type] : Model.Types)
		{
			if (Type.bLocalPlayerSubsystem)
			{
				PlayerProviders.emplace(Type.Identity.Id, NativeNames.at(Name));
			}
		}
		for (auto& API : SDK.at("apis"))
		{
			if (API.contains("nativeProviderTypeId"))
			{
				API["blueprintProviderClass"] =
				    PlayerProviders.at(API.at("nativeProviderTypeId").get_ref<const std::string&>());
			}
		}
	}
	if (Projection.Contract.contains("extensions"))
	{
		SDK["extensions"] = Projection.Contract.at("extensions");
		std::map<std::tuple<std::string, bool, std::string>, unsigned> Members;
		for (const auto& [Id, Extension] : Model.Extensions)
		{
			++Members[{Extension.Owner, Extension.bHook, Folded(NativeIdentifier(Extension.Name))}];
		}
		for (auto& Public : SDK["extensions"])
		{
			const auto& Extension = Model.Extensions.at(Public.at("id").get<std::string>());
			if (!Extension.Owner.empty())
			{
				auto Member = NativeIdentifier(Extension.Name);
				if (Members.at({Extension.Owner, Extension.bHook, Folded(Member)}) > 1)
				{
					Member += "_" + BuildTool::Hash::HashBytes(Extension.Id).substr(0, 8);
				}
				const auto Type = Model.Types.find(Extension.Owner);
				Public["sourceTypeId"] =
				    Type == Model.Types.end() ? Extension.ReflectedOwnerPath : Type->second.Identity.Id;
				Public["nativeClass"] = NativeNames.at(Extension.Owner);
				Public["nativeMember"] = std::move(Member);
				if (!Extension.ReflectedOwnerPath.empty())
				{
					NativeClassesByPath.emplace(Folded(Extension.ReflectedOwnerPath), NativeNames.at(Extension.Owner));
				}
			}
		}
	}
	std::vector<std::pair<Json*, const ResolvedType*>> BlueprintTypes;
	for (auto& Type : SDK.at("types"))
	{
		for (const auto& Description : Projection.Contract.at("types"))
		{
			if (!Projection.Lifecycle.is_null() && Description.at("typeId") == Type.at("id"))
			{
				const auto& SourceName = Description.at("cppName").get_ref<const std::string&>();
				const auto& Source = Model.Types.at(SourceName);
				const auto& NativeName = NativeNames.at(SourceName);
				Type["nativeClass"] = NativeName;
				if (!Source.BlueprintClass.empty())
				{
					NativeClassesByPath.emplace(Folded(Source.BlueprintClass), NativeName);
					BlueprintTypes.emplace_back(&Type, &Source);
				}
				else if (!Source.ReflectedPath.empty() && Source.Identity.Scope == "World")
				{
					NativeClassesByPath.emplace(Folded(Source.ReflectedPath), NativeName);
				}
				if (Description.at("scope") == "World")
				{
					Type["serviceSignature"] = Description.at("callingTableHash");
				}
				break;
			}
		}
	}
	for (const auto& [Type, Blueprint] : BlueprintTypes)
	{
		std::string Base = "UObject";
		std::set<std::string> Ancestors;
		for (const auto& Superclass : Blueprint->BlueprintSuperclasses)
		{
			if (const auto Found = NativeClassesByPath.find(Folded(Superclass)); Found != NativeClassesByPath.end())
			{
				if (Ancestors.empty())
				{
					Base = Found->second;
				}
				Ancestors.insert(Found->second);
			}
		}
		(*Type)["nativeBaseClass"] = std::move(Base);
		if (Ancestors.empty() || !SDK.contains("extensions"))
		{
			continue;
		}
		auto& Channels = SDK.at("extensions");
		std::set<std::pair<std::string, std::string>> InheritedMembers;
		for (const auto& Channel : Channels)
		{
			if (Ancestors.contains(Channel.value("nativeClass", "")))
			{
				InheritedMembers.emplace(Channel.at("kind").get_ref<const std::string&>(),
				                         Channel.at("nativeMember").get_ref<const std::string&>());
			}
		}
		const auto& Name = Type->at("nativeClass").get_ref<const std::string&>();
		for (auto& Channel : Channels)
		{
			if (Channel.value("nativeClass", "") != Name)
			{
				continue;
			}
			auto& Member = Channel.at("nativeMember").get_ref<std::string&>();
			if (InheritedMembers.contains({Channel.at("kind").get_ref<const std::string&>(), Member}))
			{
				Member.resize(std::min<std::size_t>(Member.size(), 71));
				Member += "_" + BuildTool::Hash::HashBytes(Channel.at("id").get_ref<const std::string&>()).substr(0, 8);
			}
		}
	}
	SDK["catalog"] = MakeCatalog(SDK);
	// Attach the common game catalog to a compiled host binding, including games with no reflected Mod assets.
	if (!Model.bSDKContract && !Model.Input.Modules.empty())
	{
		const auto& Owner = Model.Input.Modules.front().Name;
		auto& Host = Output.at("Host/" + Owner + "/" + Owner + ".modhost.cpp");
		const auto Text = SDK.at("catalog").dump(-1, ' ', true);
		Host += "\n#include \"ModSdkBindings.h\"\nnamespace Mod::Generated::GameCatalog\n{\n"
		        "static FString Read()\n{\n\tFString Text;\n";
		for (std::size_t Offset = 0; Offset < Text.size(); Offset += 2048)
		{
			Host += "\tText += " + GeneratedSource::Wide(Text.substr(Offset, 2048)) + ";\n";
		}
		Host += "\treturn Text;\n}\nstatic const Mod::Env::FCatalogRegistration Catalog(&Read);\n}\n";
	}
	Contract = SDK.dump(2) + '\n';
}
} // namespace

GeneratedBatch ArtifactRenderer::RenderArtifacts(GenerationModel& Model)
{
	auto Projection = ProjectionWriter::BuildProjection(Model);
	Tools::WorkflowPlan Render;
	auto Views = Render.Add(
	    [&]
	    {
		    Files Output;
		    if (!Model.bSDKContract)
		    {
			    SDKViewWriter::WriteSDK(Model, Output);
		    }
		    return Output;
	    });
	auto Bridge = Render.Add(
	    [&]
	    {
		    Files Output;
		    if (!Model.bSDKContract)
		    {
			    HostBridgeWriter::WriteHost(Model, Projection.ContractHash, Output);
		    }
		    WriteExtensions(Model, Output);
		    return Output;
	    });
	auto ABI = Render.Add(
	    [&]
	    {
		    GeneratedBatch Output;
		    Output.NativeABI = NativeABIGenerator::WriteNativeABI(Model, Output.Files, Projection.ContractHash,
		                                                          Projection.ProjectionHash, Projection.Lifecycle);
		    return Output;
	    });
	Render.Run();
	auto Batch = ABI.Take();
	Batch.Files.merge(Views.Take());
	Batch.Files.merge(Bridge.Take());
	WriteHostContentContract(Model, Batch, Projection.ContractHash);
	WriteNativeAuthoringContract(Model, Projection, Batch);
	for (auto& [Path, Text] : Batch.Files)
	{
		if (Path.ends_with(".h") || Path.ends_with(".cpp"))
		{
			Text = GeneratedSource::SourceBytes(Text);
		}
	}
	Batch.Files.merge(Model.HookSources);
	if (!Projection.Lifecycle.is_null())
	{
		Batch.Files["SDK/Public/ModExtensionABI.h"] =
		    TextFile::ReadTextFile(Model.LifecycleSource / "ModExtensionABI.h");
		Batch.Files[LifecycleExport::LifecyclePath] = std::move(Projection.LifecycleExport);
	}
	Batch.Files["Contract/" + Model.Input.ProjectName + ".modcontract.json"] = Projection.Contract.dump(2) + '\n';
	Batch.Files["Diagnostics/" + Model.Input.ProjectName + ".sources.json"] = Projection.Sources.dump(2) + '\n';
	Batch.ContractHash = std::move(Projection.ContractHash);
	Batch.ProjectionHash = std::move(Projection.ProjectionHash);
	return Batch;
}
} // namespace Mod::HeaderTool
