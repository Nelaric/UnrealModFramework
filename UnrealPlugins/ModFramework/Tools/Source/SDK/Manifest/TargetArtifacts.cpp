// Copyright (c) 2026 Nelaric Contributors
#include "TargetArtifacts.h"

#include "Contracts/ArtifactProtocol.h"
#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "SDK/Manifest/ContractValidator.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"
#include "SDK/Manifest/SDKInputs.h"

#include <algorithm>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>
#include <string_view>

namespace Mod::SDKTool
{
namespace
{
using Mod::BuildTool::Hash;
using Mod::BuildTool::Path;
constexpr char HostContentPath[] = "Contract/HostContentContract.json";

void CheckBindings(const Json& Batch, const Json& Descriptor)
{
	const std::string Client = JsonDocument::Text(Descriptor, "clientOwnerModule");
	std::set<std::string> Expected;
	for (const Json& API : Descriptor.at("apis"))
	{
		for (const bool Host : {true, false})
		{
			const Json Binding = {{"ownerModule", Host ? API.at("ownerModule") : Json(Client)},
			                      {"symbol", API.at(Host ? "hostSymbol" : "symbol")},
			                      {"exportId", API.at("id")},
			                      {"signatureHash", API.at("signatureHash")},
			                      {"projectionHash", API.at("projectionHash")}};
			if (!Expected.insert(Binding.dump()).second)
			{
				throw std::runtime_error("Duplicate declared SDK binding: " + Binding.dump());
			}
		}
	}
	for (const Json& Connection : Descriptor.at("connections"))
	{
		for (const std::string Key : {"querySymbol", "connectSymbol", "disconnectSymbol", "releaseObjectSymbol"})
		{
			const Json Binding = {{"ownerModule", Key == "querySymbol" ? Connection.at("ownerModule") : Json(Client)},
			                      {"symbol", Connection.at(Key)}};
			if (!Expected.insert(Binding.dump()).second)
			{
				throw std::runtime_error("Duplicate generated connection: " + Binding.dump());
			}
		}
	}
	for (const Json& Binding : Batch.at("requiredSymbols"))
	{
		if (!Expected.erase(Binding.dump()))
		{
			throw std::runtime_error("Unexpected or duplicate target binding: " + Binding.dump());
		}
	}
	if (!Expected.empty())
	{
		throw std::runtime_error("Missing target binding: " + *Expected.begin());
	}
}

struct PublicInputs
{
	std::map<std::string, Json> Files;
	Json Client;
	Json Connection;
	Json Lifecycle;
	Json Identity = Json::object();
};

PublicInputs ReadBatch(SDKRequest& Request, const fs::path& Manifest, const Json& Batch)
{
	PublicInputs Public;
	std::set<std::string> Seen;
	std::map<std::string, Json> Units;
	bool ContractDeclared = false;
	const std::string ClientOwner = Batch.contains("clientABI")
	                                    ? JsonDocument::Text(Batch.at("clientABI"), "clientOwnerModule")
	                                    : Path::PathToUtf8(Request.Project.stem()) + "ModClient";
	PortableNames::Identifier(ClientOwner);
	const std::string ClientPath = "Client/" + ClientOwner + "/" + ClientOwner + ".modclient.cpp";
	for (const Json& Item : Batch.at("generatedFiles"))
	{
		const auto Relative = JsonDocument::Text(Item, "path");
		PortableNames::PortablePath(Relative);
		const auto File = Path::ResolveGeneratedPath(Manifest.parent_path(), Relative);
		const auto Digest = JsonDocument::Text(Item, "contentHash");
		if (!Seen.insert(PortableNames::Fold(Relative)).second || Hash::HashFile(File) != Digest)
		{
			throw std::runtime_error("Duplicate or changed generated input: " + Relative);
		}
		const auto Role = JsonDocument::Text(Item, "role");
		if (Role == "ClientSource" || Role == "HostBinding" || Role == "HostRegistration" ||
		    Role == "CompileVerification")
		{
			const std::string Owner = JsonDocument::Text(Item, "ownerModule");
			if ((Role == "ClientSource") != (Owner == ClientOwner && Relative == ClientPath))
			{
				throw std::runtime_error("Invalid generated source ownership: " + Relative);
			}
			Units.emplace(Relative, Json{{"source", Relative}, {"ownerModule", Owner}, {"role", Role}});
		}
		const Json Artifact = {{"role", Role},
		                       {"relativePath", Relative},
		                       {"sourcePath", Path::PathToUtf8(File)},
		                       {"contentHash", Digest}};
		if (Role == "ClientSource" && Relative == ClientPath && Item.at("ownerModule") == ClientOwner)
		{
			Public.Client = Artifact;
		}
		else if (Role == "SdkHeader" && Relative.starts_with("SDK/Public/") &&
		         (File.extension() == ".h" || File.extension() == ".hpp"))
		{
			// Shared UE client inputs stay with GameExport. The wasm32 include
			// tree is generated once from the target-independent SDK contract.
			Public.Files.emplace(Relative, Artifact);
		}
		else if (Role == "Contract" && Relative == HostContentPath)
		{
			// Targets may carry different local catalogs. Compare the portable
			// identity, but ship the exact resource from the selected editor.
			const auto ContentDigest = JsonDocument::Text(Batch, "hostContentDigest");
			Hash::RequireDigest(ContentDigest, "hostContentDigest");
			if (Path::SamePath(File.parent_path(), Request.ContractFile.parent_path()))
			{
				Request.HostContentArtifact = Artifact;
				Request.HostContentArtifact["hostContentDigest"] = ContentDigest;
			}
			SDKInputs::AddInput(Request, File);
			Public.Identity[Relative] = ContentDigest;
			continue;
		}
		else if (Role == "Contract" && Relative == Request.Contract.value("connectionDescriptor", ""))
		{
			Public.Connection = Artifact;
		}
		else if (Role == "SdkResource" && Request.Contract.contains("modLifecycle") &&
		         Request.Contract.at("modLifecycle").at("resource") == Relative &&
		         Request.Contract.at("modLifecycle").at("resourceHash") == Digest)
		{
			Public.Lifecycle = Artifact;
		}
		else if (Role == "Contract" && Digest == Hash::HashFile(Request.ContractFile))
		{
			ContractDeclared = true;
		}
		else
		{
			continue;
		}
		SDKInputs::AddInput(Request, File);
		Public.Identity[Relative] = Digest;
	}
	for (const auto& Unit : Batch.at("compilationUnits"))
	{
		const auto Found = Units.find(JsonDocument::Text(Unit, "source"));
		if (Found == Units.end() || Found->second != Unit)
		{
			throw std::runtime_error("Invalid or duplicate UBT compilation unit: " + Unit.dump());
		}
		Units.erase(Found);
	}
	if (!Units.empty())
	{
		throw std::runtime_error("Missing UBT compilation unit: " + Units.begin()->first);
	}
	if (Request.Contract.contains("hostContentDigest") != Batch.contains("hostContentDigest") ||
	    (Batch.contains("hostContentDigest") &&
	     Request.Contract.at("hostContentDigest") != Batch.at("hostContentDigest")))
	{
		throw std::runtime_error("SDK contract and build target disagree on the host content identity.");
	}
	if (Batch.contains("hostContentDigest") != Public.Identity.contains(HostContentPath))
	{
		throw std::runtime_error("The host content identity and contract resource must be exported together.");
	}
	if (!ContractDeclared || Public.Client.is_null() || Public.Connection.is_null() ||
	    (Request.Contract.contains("modLifecycle") && Public.Lifecycle.is_null()))
	{
		throw std::runtime_error(
		    "Missing declared contract, shared Client source, ABI descriptor or lifecycle export.");
	}
	for (const Json& API : Request.Contract.at("apis"))
	{
		if (!Public.Files.contains(JsonDocument::Text(API.at("native"), "header")))
		{
			throw std::runtime_error("Missing public SDK header for " + JsonDocument::Text(API, "id"));
		}
	}
	CheckBindings(Batch,
	              JsonDocument::ReadJson(Path::PathFromUtf8(JsonDocument::Text(Public.Connection, "sourcePath"))));
	return Public;
}

void CollectAuthoring(SDKRequest& Request, const Json& Providers)
{
	if (!Providers.is_object())
	{
		throw std::runtime_error("Missing active ModEnv authoring registrations.");
	}
	std::map<std::string, Json> Files;
	std::set<std::string> Unique;
	const std::regex Name("[A-Za-z][A-Za-z0-9_.-]{0,94}");
	const std::regex Class("[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*");
	for (const auto& [Id, Registration] : Providers.items())
	{
		const auto Adapter = JsonDocument::Text(Registration, "adapter");
		const auto Root = fs::canonical(Path::PathFromUtf8(JsonDocument::Text(Registration, "directory")));
		if (!std::regex_match(Id, Name) || !std::regex_match(Adapter, Class) ||
		    !fs::is_regular_file(Root / "Adapter.h") || Path::IsInside(Request.Output, Root) ||
		    Path::IsInside(Root, Request.Output))
		{
			throw std::runtime_error("Invalid authoring adapter in target: " + Id);
		}
		const std::string Directory = Hash::HashBytes(Id).substr(0, 24);
		Request.Authoring[Id] = {{"adapter", Adapter}, {"key", Directory}};
		for (const auto& Item : fs::recursive_directory_iterator(Root))
		{
			if (Item.is_symlink() || (!Item.is_directory() && !Item.is_regular_file()))
			{
				throw std::runtime_error("Authoring tools must contain regular files: " +
				                         Path::PathToUtf8(Item.path()));
			}
			if (Item.is_directory())
			{
				continue;
			}
			auto Relative = Path::PathToUtf8(Item.path().lexically_relative(Root));
			std::replace(Relative.begin(), Relative.end(), '\\', '/');
			PortableNames::PortablePath(Relative);
			const bool Resource = Relative.starts_with("Resources/");
			if (!Resource && !Relative.ends_with(".h") && !Relative.ends_with(".inl"))
			{
				throw std::runtime_error("Place non-header authoring assets in Resources/: " + Relative);
			}
			const auto Target =
			    Resource ? "Resources/Authoring/" + Directory + "/" + Relative.substr(10)
			             : "Source/DevelopmentEditor/Private/Packaging/Adapters/" + Directory + "/" + Relative;
			if (!Unique.insert(PortableNames::Fold(Target)).second)
			{
				throw std::runtime_error("Duplicate authoring asset: " + Target);
			}
			Files.emplace(Target, Json{{"relativePath", Target},
			                           {"sourcePath", Path::PathToUtf8(Item.path())},
			                           {"contentHash", Hash::HashFile(Item.path())}});
		}
	}
	for (auto& [NameKey, File] : Files)
	{
		SDKInputs::AddInput(Request, Path::PathFromUtf8(JsonDocument::Text(File, "sourcePath")));
		Request.AuthorFiles.push_back(std::move(File));
	}
}
} // namespace

void TargetArtifacts::ReadTargets(SDKRequest& Request)
{
	const Json& Targets = Request.Document.at("targets");
	if (!Targets.is_array() || Targets.empty() || Targets.size() > 256)
	{
		throw std::runtime_error("targets requires 1 to 256 UBT generations.");
	}
	std::set<std::string> Profiles;
	Json Identity, Providers;
	for (const Json& Target : Targets)
	{
		const auto Manifest = fs::canonical(
		    Path::ResolvePath(Request.File.parent_path(), JsonDocument::Text(Target, "generatedManifest")));
		if (Mod::BuildTool::Path::IsInside(Request.Output, Manifest.parent_path()))
		{
			throw std::runtime_error("SDK output overlaps the generated input root.");
		}
		const Json Batch = JsonDocument::ReadJson(Manifest);
		JsonDocument::RequireFormat(Batch, Tools::ArtifactProtocol::GeneratedArtifacts.Name,
		                            Tools::ArtifactProtocol::GeneratedArtifacts.Version);
		if (Batch.at("purpose") != (Request.bContractOnly ? "SdkContract" : "Host"))
		{
			throw std::runtime_error("The generation purpose differs from the requested SDK workflow.");
		}
		if (Batch.at("status") != "Complete" || Batch.at("unresolvedTypeCount") != 0 ||
		    Batch.at("outputLayout") != "Flat")
		{
			throw std::runtime_error("Expected a complete flat UBT generation.");
		}
		Json Profile;
		for (const char* Field : {"target", "platform", "architecture", "configuration"})
		{
			Profile[Field] = JsonDocument::Text(Target, Field);
			if (Profile.at(Field) != Batch.at(Field))
			{
				throw std::runtime_error(std::string("Wrong UBT generation for ") + Field);
			}
		}
		if (!Profiles.insert(Profile.dump()).second)
		{
			throw std::runtime_error("Duplicate SDK target: " + Profile.dump());
		}
		for (const char* Field : {"contractHash", "projectionHash", "nativeABIHash"})
		{
			if (Batch.at(Field) != Request.Contract.at(Field))
			{
				throw std::runtime_error(std::string("Mixed SDK target generations: ") + Field);
			}
		}
		const auto Public = ReadBatch(Request, Manifest, Batch);
		if (Identity.is_null())
		{
			Identity = Public.Identity;
			Providers = Batch.at("authoring");
			CollectAuthoring(Request, Providers);
			for (const auto& [Name, Header] : Public.Files)
			{
				Request.Headers.push_back(Header);
			}
			Request.ClientSource = Public.Client;
			Request.ConnectionArtifact = Public.Connection;
			Request.LifecycleArtifact = Public.Lifecycle;
			ContractValidator::ValidateConnectionDescriptor(Request);
			const auto Client = Path::PathFromUtf8(JsonDocument::Text(Public.Client, "relativePath"));
			const auto Owner = Path::PathToUtf8(Client.parent_path().filename());
			constexpr std::string_view Suffix = "ModClient";
			if (!Owner.ends_with(Suffix) || Owner.size() == Suffix.size())
			{
				throw std::runtime_error("Invalid generated Client module identity.");
			}
			const auto NativeNamespace = Owner.substr(0, Owner.size() - Suffix.size());
			if (Request.Document.value("nativeNamespace", NativeNamespace) != NativeNamespace)
			{
				throw std::runtime_error(
				    "Config/DefaultGameMod.ini [ModSDK] changed the native namespace. Rebuild the host targets.");
			}
			Request.Document["nativeNamespace"] = NativeNamespace;
		}
		else if (Identity != Public.Identity || Providers != Batch.at("authoring"))
		{
			throw std::runtime_error("Conflicting public SDK artifacts across targets.");
		}
		// Retain the producer identity for the UE target. A different WASM
		// contract cannot share a single generated module across these targets.
		if (Request.HasWasmAuthoring() && Batch.contains("wasm") && Batch.at("wasm") != Request.Contract.at("wasm"))
		{
			throw std::runtime_error("Mismatched wasm32 producer contract: " + Path::PathToUtf8(Manifest));
		}
		Profile["generationId"] = JsonDocument::Text(Batch, "generationId");
		Hash::RequireDigest(Profile.at("generationId").get<std::string>(), "generationId");
		Profile["generatedManifest"] = Path::PathToUtf8(Manifest);
		Request.Targets.push_back(Profile);
		SDKInputs::AddInput(Request, Manifest);
	}
	// A setting change must invalidate snapshots in both directions.
	// A missing contract must never select fixed cooking by accident.
	if (Request.Document.value("bEnableCrossPlatformMod", false) != Identity.contains(HostContentPath))
	{
		throw std::runtime_error("The host content snapshot does not match the game's cross-platform Mod setting. "
		                         "Regenerate the game SDK from current host exports.");
	}
	if (Identity.contains(HostContentPath) && Request.HostContentArtifact.is_null())
	{
		throw std::runtime_error("Missing host content contract for the selected Editor generation.");
	}
}
} // namespace Mod::SDKTool
