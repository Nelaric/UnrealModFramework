// Copyright (c) 2026 Nelaric Contributors
#include "BundlePublisher.h"

#include "Common/Files/Path.h"
#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Build/StageFiles.h"
#include "ModSDKTool/src/Build/Workspace.h"
#include "ModSDKTool/src/Bundle/SdkBundle.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <filesystem>
#include <stdexcept>

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

bool BundlePublisher::ValidateCurrentDestination(const fs::path& Output)
{
	const auto Directory = Path::FileSystemPath(Output);
	const auto Status = fs::symlink_status(Directory);
	if (!fs::exists(Status))
	{
		return false;
	}
	const auto ManifestFile = Directory / "Manifest.json";
	if (fs::is_directory(Status) &&
	    PathRelations::SamePath(fs::canonical(Directory),
	                            fs::canonical(Directory.parent_path()) / Directory.filename()) &&
	    fs::is_regular_file(fs::symlink_status(ManifestFile)))
	{
		const auto Manifest = JsonDocument::ReadJson(ManifestFile);
		if (Manifest.value("format", "") == "UMF.ModSdkBundle" && Manifest.value("schemaVersion", 0) == 4 &&
		    Manifest.value("development", false) && Manifest.value("publication", "") == "Current")
		{
			return true;
		}
	}
	throw std::runtime_error("Cannot replace a directory that is not the project's current SDK: " +
	                         Path::PathToUtf8(Output));
}

void BundlePublisher::Publish(const SdkRequest& Request, const fs::path& Stage)
{
	const bool bCurrent = Request.Publication == SdkPublication::Current;
	const auto Parent = Request.Output.parent_path();
	// Assemble on the destination's filesystem before exchanging the verified bundle.
	const Workspace Publication(bCurrent ? Parent / ".sdk-stage" : Parent,
	                            bCurrent ? Workspace::Layout::Fixed : Workspace::Layout::Temporary);
	const auto Incoming = Publication.Root / "SDK";
	StageFiles::CopyTree(Stage, Incoming);
	SdkBundle::InspectSdk(Incoming);
	if (bCurrent && ValidateCurrentDestination(Request.Output))
	{
		StageFiles::ReplaceDirectory(Incoming, Request.Output);
		return;
	}
	if (fs::exists(Path::FileSystemPath(Request.Output)))
	{
		throw std::runtime_error("A published SDK is immutable; choose a new versioned output directory.");
	}
	fs::rename(Path::FileSystemPath(Incoming), Path::FileSystemPath(Request.Output));
}
} // namespace Mod::SdkTool
