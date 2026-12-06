// Copyright (c) 2026 Nelaric Contributors
#include "SDKInputs.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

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
	const auto Capture = [&Directory](Json& Artifact)
	{
		const auto Relative = JsonDocument::Text(Artifact, "relativePath");
		const auto Bytes = File::ReadFile(Path::PathFromUtf8(JsonDocument::Text(Artifact, "sourcePath")));
		if (Hash::HashBytes(Bytes) != JsonDocument::Text(Artifact, "contentHash"))
		{
			throw std::runtime_error("A generated SDK input changed before the build: " + Relative);
		}
		const auto Destination = Path::ResolveGeneratedPath(Directory, Relative);
		File::WriteFileAtomically(Destination, Bytes);
		Artifact["sourcePath"] = Path::PathToUtf8(Destination);
	};
	for (auto& Header : Request.Headers)
	{
		Capture(Header);
	}
	for (auto* Artifact : {&Request.ClientSource, &Request.ConnectionArtifact, &Request.LifecycleArtifact})
	{
		if (!Artifact->is_null())
		{
			Capture(*Artifact);
		}
	}
}
} // namespace Mod::SDKTool
