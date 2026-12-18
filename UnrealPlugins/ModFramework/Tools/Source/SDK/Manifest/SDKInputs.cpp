// Copyright (c) 2026 Nelaric Contributors
#include "SDKInputs.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "Execution/WorkflowPlan.h"
#include "SDK/Manifest/JsonDocument.h"

#include <filesystem>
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
	for (auto* Artifact : {&Request.ClientSource, &Request.ConnectionArtifact, &Request.LifecycleArtifact})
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
		                    const auto Bytes =
		                        File::ReadFile(Path::PathFromUtf8(JsonDocument::Text(*Artifact, "sourcePath")));
		                    if (Hash::HashBytes(Bytes) != JsonDocument::Text(*Artifact, "contentHash"))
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
