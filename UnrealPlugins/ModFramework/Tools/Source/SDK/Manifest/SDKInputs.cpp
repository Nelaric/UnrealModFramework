// Copyright (c) 2026 Nelaric Contributors
#include "SDKInputs.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "Common/HostContentContract.h"
#include "Execution/WorkflowPlan.h"
#include "SDK/Manifest/JsonDocument.h"

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

void SDKInputs::AddInput(SDKRequest& Request, const fs::path& File)
{
	const std::string Path = Mod::BuildTool::Path::PathToUtf8(fs::canonical(File));
	for (const Json& Input : Request.Inputs)
	{
		if (Input.at("path") == Path)
		{
			return;
		}
	}
	Request.Inputs.push_back({{"path", Path}, {"contentHash", Mod::BuildTool::Hash::HashFile(File)}});
}

std::string SDKInputs::ReadHostContent(const fs::path& File, std::string_view FileHash, std::string_view Digest,
                                       std::string_view ProjectName, std::string_view ContractHash)
{
	using namespace Mod::BuildTool;
	Hash::RequireDigest(Digest, "hostContentDigest");
	// Reflection and shader catalogs can exceed the normal SDK JSON limit.
	// Bound this resource separately and hash exactly the bytes we parse.
	std::ifstream Input(Path::FileSystemPath(File), std::ios::binary | std::ios::ate);
	const std::streamoff Size = Input.tellg();
	if (Size <= 0 || Size > 256 * 1024 * 1024)
	{
		throw std::runtime_error("Missing or oversized host content contract: " + Path::PathToUtf8(File));
	}
	std::string Bytes(static_cast<std::size_t>(Size), '\0');
	if (!Input.seekg(0).read(Bytes.data(), Size) || Input.peek() != std::ifstream::traits_type::eof() ||
	    Hash::HashBytes(Bytes) != FileHash)
	{
		throw std::runtime_error("Host content contract changed: " + Path::PathToUtf8(File));
	}
	const auto Content = Json::parse(Bytes);
	if (JsonDocument::Text(Content, "projectName") != ProjectName ||
	    JsonDocument::Text(Content, "apiContractHash") != ContractHash ||
	    JsonDocument::Text(Content, "hostContentDigest") != Digest || Tools::HostContentDigest(Content) != Digest)
	{
		throw std::runtime_error("The host content contract does not match the selected game.");
	}
	return Bytes;
}

void SDKInputs::SnapshotArtifacts(SDKRequest& Request, const fs::path& Directory)
{
	using namespace Mod::BuildTool;
	struct Snapshot
	{
		Json* Artifact;
		fs::path Destination;
	};
	std::vector<Snapshot> Files;
	std::set<fs::path, Path::Less> Paths;
	const auto Add = [&](Json& Artifact)
	{
		auto Destination = Path::ResolveGeneratedPath(Directory, JsonDocument::Text(Artifact, "relativePath"));
		if (!Paths.insert(Destination).second)
		{
			throw std::runtime_error("Multiple SDK artifacts map to " + Path::PathToUtf8(Destination));
		}
		Files.push_back({&Artifact, std::move(Destination)});
	};
	for (auto& Tool : Request.AuthorFiles)
	{
		Add(Tool);
	}
	for (auto& Header : Request.Headers)
	{
		Add(Header);
	}
	for (auto* Artifact :
	     {&Request.ClientSource, &Request.ConnectionArtifact, &Request.LifecycleArtifact, &Request.HostContentArtifact})
	{
		if (!Artifact->is_null())
		{
			Add(*Artifact);
		}
	}
	Tools::CollectTasks(Files.size(), Tools::TaskResource::CPU,
	                    [&](std::size_t Index)
	                    {
		                    const auto& [Artifact, Destination] = Files[Index];
		                    const auto Input = Path::PathFromUtf8(JsonDocument::Text(*Artifact, "sourcePath"));
		                    const auto Digest = JsonDocument::Text(*Artifact, "contentHash");
		                    if (Artifact == &Request.HostContentArtifact)
		                    {
			                    const auto Bytes =
			                        ReadHostContent(Input, Digest, JsonDocument::Text(*Artifact, "hostContentDigest"),
			                                        JsonDocument::Text(Request.Document.at("game"), "projectName"),
			                                        JsonDocument::Text(Request.Contract, "contractHash"));
			                    File::WriteFileAtomically(Destination, Bytes);
			                    return true;
		                    }
		                    const auto Bytes = File::ReadFile(Input);
		                    if (Hash::HashBytes(Bytes) != Digest)
		                    {
			                    throw std::runtime_error("A generated SDK input changed before the build: " +
			                                             JsonDocument::Text(*Artifact, "relativePath"));
		                    }
		                    File::WriteFileAtomically(Destination, Bytes);
		                    return true;
	                    });
	for (const auto& [Artifact, Destination] : Files)
	{
		(*Artifact)["sourcePath"] = Path::PathToUtf8(Destination);
	}
}
} // namespace Mod::SDKTool
