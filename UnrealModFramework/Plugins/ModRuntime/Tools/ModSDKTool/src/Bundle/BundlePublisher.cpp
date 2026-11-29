// Copyright (c) 2026 Nelaric Contributors
#include "BundlePublisher.h"

#include "Common/Files/Path.h"
#include "Common/Files/TemporaryName.h"
#include "ModSDKTool/src/Build/StageFiles.h"
#include "ModSDKTool/src/Bundle/SdkBundle.h"

#include <filesystem>
#include <stdexcept>
#include <system_error>

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

void BundlePublisher::Publish(const SdkRequest& Request, const fs::path& Stage)
{
	fs::create_directories(Path::FileSystemPath(Request.Output.parent_path()));
	// Keep the sibling stage short: UE precompiled outputs have deep paths.
	const fs::path Incoming =
	    Request.Output.parent_path() /
	    Mod::BuildTool::Path::PathFromUtf8(".mst-" + Mod::BuildTool::TemporaryName::UniqueSuffix());
	if (!fs::create_directory(Path::FileSystemPath(Incoming)))
	{
		throw std::runtime_error("Cannot create the bundle's sibling publication directory.");
	}
	try
	{
		StageFiles::CopyTree(Stage, Incoming);
		SdkBundle::InspectSdk(Incoming);
		if (fs::exists(Path::FileSystemPath(Request.Output)))
		{
			throw std::runtime_error("A published SDK is immutable; choose a new versioned output directory.");
		}
		fs::rename(Path::FileSystemPath(Incoming), Path::FileSystemPath(Request.Output));
	}
	catch (...)
	{
		std::error_code Ignored;
		fs::remove_all(Path::FileSystemPath(Incoming), Ignored);
		throw;
	}
}
} // namespace Mod::SdkTool
