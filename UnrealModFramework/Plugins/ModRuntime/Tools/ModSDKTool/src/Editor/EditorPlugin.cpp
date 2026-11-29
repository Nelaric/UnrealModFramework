// Copyright (c) 2026 Nelaric Contributors
#include "EditorPlugin.h"

#include "Common/Files/BuildLock.h"
#include "Common/Files/Path.h"
#include "ModSDKTool/src/Build/BuildProgress.h"
#include "ModSDKTool/src/Build/StageFiles.h"
#include "ModSDKTool/src/Build/Workspace.h"
#include "ModSDKTool/src/Editor/EditorPackage.h"
#include "ModSDKTool/src/Editor/PluginSources.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <system_error>

#ifdef _WIN32
#include "ModSDKTool/src/Process/Handle.h"

#include <ktmw32.h>
#else
#include <cerrno>
#include <stdio.h>
#ifdef __linux__
#include <fcntl.h>
#endif
#endif

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::BuildLock;
using Mod::BuildTool::Path;

namespace
{
bool ValidatePackageDestination(const fs::path& Output)
{
	const fs::file_status Status = fs::symlink_status(Path::FileSystemPath(Output));
	if (Status.type() == fs::file_type::not_found)
	{
		return false;
	}

	const fs::path Descriptor =
	    Path::FileSystemPath(Output / (std::string(PluginSources::DevelopmentPluginName) + ".uplugin"));
	if (fs::is_directory(Status) && fs::is_regular_file(fs::symlink_status(Descriptor)))
	{
		const auto Plugin = JsonDocument::ReadJson(Descriptor);
		const auto Modules = Plugin.find("Modules");
		if (Plugin.contains("Installed") && Plugin.at("Installed") == true && Modules != Plugin.end() &&
		    Modules->is_array() &&
		    std::any_of(Modules->begin(), Modules->end(),
		                [](const auto& Module) {
			                return Module.contains("Name") && Module.at("Name") == PluginSources::DevelopmentModuleName;
		                }))
		{
			return true;
		}
	}
	throw std::runtime_error("Refusing to replace a directory without an installed ModDevelopmentSDKEditor: " +
	                         Path::PathToUtf8(Output));
}

void ReplaceDevelopmentPlugin(const fs::path& Incoming, const fs::path& Output)
{
#ifdef _WIN32
	const fs::path Previous = Path::FileSystemPath(Incoming.parent_path() / "Previous");
	const fs::path NativeIncoming = Path::FileSystemPath(Incoming);
	const fs::path NativeOutput = Path::FileSystemPath(Output);
	// Both moves become visible at commit. Closing an uncommitted transaction rolls them back.
	const Handle Transaction{CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr)};
	if (Transaction.Value == INVALID_HANDLE_VALUE ||
	    !MoveFileTransactedW(NativeOutput.c_str(), Previous.c_str(), nullptr, nullptr, 0, Transaction.Value) ||
	    !MoveFileTransactedW(NativeIncoming.c_str(), NativeOutput.c_str(), nullptr, nullptr, 0, Transaction.Value) ||
	    !CommitTransaction(Transaction.Value))
	{
		const std::error_code Error(static_cast<int>(GetLastError()), std::system_category());
		throw fs::filesystem_error("Cannot atomically replace the authoring plugin (requires local NTFS)", Output,
		                           Error);
	}
#else
#ifdef __APPLE__
	const int Result = renamex_np(Incoming.c_str(), Output.c_str(), RENAME_SWAP);
#else
	const int Result = renameat2(AT_FDCWD, Incoming.c_str(), AT_FDCWD, Output.c_str(), RENAME_EXCHANGE);
#endif
	if (Result != 0)
	{
		const std::error_code Error(errno, std::generic_category());
		throw fs::filesystem_error("Cannot atomically replace the authoring plugin", Output, Error);
	}
#endif
}
} // namespace

void EditorPlugin::BuildEditorPlugin(const EditorBuild& Editor, const fs::path& Package)
{
	const fs::path Absolute = fs::absolute(Package);
	const fs::path Destination = Absolute.has_filename() ? Absolute : Absolute.parent_path();
	// Resolve the parent while keeping the output entry itself available for symlink checks.
	fs::path Output = (fs::weakly_canonical(Destination.parent_path()) / Destination.filename()).lexically_normal();
	if (!Output.has_filename())
	{
		Output = Output.parent_path();
	}
	if (!Output.has_filename())
	{
		throw std::runtime_error("The package output must name a directory below the filesystem root.");
	}
	const BuildLock Lock(Output, ".mst-lock");
	ValidatePackageDestination(Output);

	const Workspace Work(fs::temp_directory_path());
	const fs::path StagedPackage = Work.Root / "p";
	EditorPackage::BuildDevelopmentPlugin(Editor, Work.Root, StagedPackage);

	// Stage on the output's filesystem before publishing the verified package.
	const Workspace Incoming(Path::FileSystemPath(Output.parent_path()));
	const fs::path IncomingPackage = Incoming.Root / "Package";
	StageFiles::CopyTree(StagedPackage, IncomingPackage);
	if (ValidatePackageDestination(Output))
	{
		ReplaceDevelopmentPlugin(IncomingPackage, Output);
	}
	else
	{
		fs::rename(IncomingPackage, Path::FileSystemPath(Output));
	}
	BuildProgress::ReportStage("Publish", "Published verified authoring plugin at " + Path::PathToUtf8(Output));
}
} // namespace Mod::SdkTool
