// Copyright (c) 2026 Nelaric Contributors
#include "BundlePublisher.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Files/TemporaryName.h"
#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <filesystem>
#include <stdexcept>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

namespace
{
constexpr char CurrentFormat[] = "UMF.CurrentModSDK";

void CreateDirectDirectory(const fs::path& Directory)
{
	const auto Native = Path::FileSystemPath(Directory);
	fs::create_directories(Native);
	if (!fs::is_directory(fs::symlink_status(Native)) ||
	    !PathRelations::SamePath(fs::canonical(Native), fs::canonical(Native.parent_path()) / Native.filename()))
	{
		throw std::runtime_error("The SDK version directory is redirected: " + Path::PathToUtf8(Directory));
	}
}
} // namespace

fs::path BundlePublisher::NextVersion(const fs::path& Platform)
{
	CreateDirectDirectory(Platform);
	const auto Current = Platform / "Current.json";
	const auto Status = fs::symlink_status(Path::FileSystemPath(Current));
	if (fs::exists(Status))
	{
		if (!fs::is_regular_file(Status))
		{
			throw std::runtime_error("The SDK version record must be a regular file: " + Path::PathToUtf8(Current));
		}
		JsonDocument::RequireFormat(JsonDocument::ReadJson(Current), CurrentFormat, {1});
	}
	const auto Versions = Platform / "Versions";
	CreateDirectDirectory(Versions);
	return Versions / Mod::BuildTool::TemporaryName::UniqueSuffix();
}

void BundlePublisher::RecordCurrent(const fs::path& Platform, const SDKRequest& Request)
{
	const Json Current = {{"format", CurrentFormat},
	                      {"schemaVersion", 1},
	                      {"bundle", Path::PathToUtf8(Request.Output.lexically_relative(Platform))},
	                      {"pluginName", Request.Document.at("pluginName")},
	                      {"sdkVersion", Request.Document.at("sdkVersion")},
	                      {"inputFingerprint", Request.Fingerprint}};
	Mod::BuildTool::File::WriteFileAtomically(Platform / "Current.json", Current.dump(2) + '\n');
}
} // namespace Mod::SDKTool
