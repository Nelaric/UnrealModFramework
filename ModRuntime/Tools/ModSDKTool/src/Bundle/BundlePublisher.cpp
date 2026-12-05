// Copyright (c) 2026 Nelaric Contributors
#include "BundlePublisher.h"

#include "Common/Files/EditorSDKPaths.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Files/TemporaryName.h"
#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Build/StageFiles.h"
#include "ModSDKTool/src/Build/Workspace.h"
#include "ModSDKTool/src/Bundle/SDKBundle.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

namespace
{
bool IsDirectDirectory(const fs::path& Directory)
{
	return fs::is_directory(fs::symlink_status(Directory)) &&
	       PathRelations::SamePath(fs::canonical(Directory),
	                               fs::canonical(Directory.parent_path()) / Directory.filename());
}

Json ReadOwnedJson(const fs::path& File)
{
	return fs::is_regular_file(fs::symlink_status(File)) ? JsonDocument::ReadJson(File) : Json::object();
}

bool IsFinishedTask(const fs::path& Directory)
{
	const auto Task = ReadOwnedJson(Directory / "Task.json");
	const auto Stage = Task.value("stage", "");
	return Task.value("format", "") == "UMF.EditorSdkTask" &&
	       Task.value("taskId", "") == Path::PathToUtf8(Directory.filename()) &&
	       (Stage == "Completed" || Stage == "Failed" || Stage == "Cancelled");
}

bool IsLegacyOutput(const fs::path& Entry, const fs::path& ReplacedPlatform)
{
	const auto Name = Path::PathToUtf8(Entry.filename());
	if (Name == "Result.json")
	{
		return ReadOwnedJson(Entry).value("format", "") == "UMF.SdkResult";
	}
	if (!IsDirectDirectory(Entry))
	{
		return false;
	}
	if (Name == ".sdk-stage")
	{
		const auto Marker = Entry / ".umf-sdk-workspace";
		return fs::is_regular_file(fs::symlink_status(Marker)) &&
		       Mod::BuildTool::File::ReadFile(Marker) == "UMF SDK workspace\n";
	}
	if (Name == "Current-SDK")
	{
		const auto Manifest = ReadOwnedJson(Entry / "Manifest.json");
		return Manifest.value("format", "") == "UMF.ModSdkBundle" && Manifest.value("publication", "") == "Current";
	}
	if (Entry.filename() == ReplacedPlatform)
	{
		return !fs::is_empty(Entry) && BundlePublisher::ValidateCurrentDestination(Entry);
	}
	bool bFoundSDK = false;
	for (const auto& Child : fs::directory_iterator(Entry))
	{
		if (!IsDirectDirectory(Child.path()))
		{
			return false;
		}
		if (Name == "Tasks")
		{
			if (!IsFinishedTask(Child.path()))
			{
				return false;
			}
			continue;
		}
		const auto Fingerprint = Path::PathToUtf8(Child.path().filename());
		if (Fingerprint.size() != 64 || Fingerprint.find_first_not_of("0123456789abcdef") != Fingerprint.npos)
		{
			return false;
		}
		const auto Manifest = ReadOwnedJson(Child.path() / "Manifest.json");
		if (Manifest.value("format", "") != "UMF.ModSdkBundle" || !Manifest.value("development", false) ||
		    Manifest.value("pluginName", "") != Name || Manifest.value("inputFingerprint", "") != Fingerprint)
		{
			return false;
		}
		bFoundSDK = true;
	}
	constexpr std::string_view PreviousPluginPrefix = "GameModSDK_";
	return Name == "Tasks" || bFoundSDK ||
	       (Name.starts_with(PreviousPluginPrefix) && Name.size() == PreviousPluginPrefix.size() + 32 &&
	        Name.find_first_not_of("0123456789abcdef", PreviousPluginPrefix.size()) == Name.npos);
}

void ArchiveLegacyOutputs(const fs::path& Output, const fs::path& ReplacedPlatform = {})
{
	if (!IsDirectDirectory(Output))
	{
		return;
	}
	std::vector<fs::path> Legacy;
	for (const auto& Entry : fs::directory_iterator(Output))
	{
		try
		{
			if (IsLegacyOutput(Entry.path(), ReplacedPlatform))
			{
				Legacy.push_back(Entry.path());
			}
		}
		catch (const std::exception&)
		{
			// Only move data whose SDK ownership can be established.
		}
	}
	if (Legacy.empty())
	{
		return;
	}
	const auto Archive = Output.parent_path() / "DevelopmentSDKLegacy";
	fs::create_directories(Archive);
	if (!IsDirectDirectory(Archive))
	{
		throw std::runtime_error("The previous SDK output archive is redirected: " + Path::PathToUtf8(Archive));
	}
	for (const auto& Entry : Legacy)
	{
		auto Destination = Archive / Entry.filename();
		if (fs::exists(fs::symlink_status(Destination)))
		{
			Destination += "." + Mod::BuildTool::TemporaryName::UniqueSuffix();
		}
		std::error_code Error;
		fs::rename(Entry, Destination, Error);
		if (Error)
		{
			std::cerr << "Cannot archive previous SDK output " << Path::PathToUtf8(Entry) << ": " << Error.message()
			          << '\n';
		}
	}
}
} // namespace

bool BundlePublisher::ValidateCurrentDestination(const fs::path& Platform)
{
	const auto Directory = Path::FileSystemPath(Platform);
	if (!fs::exists(fs::symlink_status(Directory)))
	{
		return false;
	}
	if (IsDirectDirectory(Directory))
	{
		fs::directory_iterator Entry(Directory), End;
		if (Entry == End)
		{
			return true;
		}
		const auto Plugin = Entry->path();
		if (++Entry == End && IsDirectDirectory(Plugin))
		{
			const auto Manifest = ReadOwnedJson(Plugin / "Manifest.json");
			if (Manifest.value("format", "") == "UMF.ModSdkBundle" && Manifest.value("schemaVersion", 0) == 5 &&
			    Manifest.value("publication", "") == "Current" &&
			    Manifest.value("pluginName", "") == Path::PathToUtf8(Plugin.filename()))
			{
				return true;
			}
		}
	}
	throw std::runtime_error("Cannot replace a platform directory with unrelated contents: " +
	                         Path::PathToUtf8(Platform));
}

void BundlePublisher::Publish(const SDKRequest& Request, const fs::path& Stage)
{
	const auto Parent = Request.Output.parent_path();
	if (Request.Publication == SDKPublication::Current)
	{
		const auto NativeOutput = Path::FileSystemPath(Parent.parent_path());
		fs::create_directories(NativeOutput);
		const auto Output = fs::canonical(NativeOutput);
		const auto StageDirectory = Path::PathFromUtf8("." + Path::PathToUtf8(Output.filename()) + "Stage");
		const Workspace Publication(Output.parent_path() / StageDirectory, Workspace::Layout::FixedTemporary);
		const auto Incoming = Publication.Root / "Platform";
		const auto Plugin = Incoming / Request.Output.filename();
		StageFiles::CopyTree(Stage, Plugin);
		SDKBundle::InspectSDK(Plugin);
		if (ValidateCurrentDestination(Parent))
		{
			StageFiles::ReplaceDirectory(Incoming, Parent);
		}
		else
		{
			fs::rename(Path::FileSystemPath(Incoming), Path::FileSystemPath(Parent));
		}
		try
		{
			ArchiveLegacyOutputs(Output);
			ArchiveLegacyOutputs(Path::FileSystemPath(Tools::EditorSDKPaths::LegacyOutputDirectory(Request.Project)),
			                     Parent.filename());
		}
		catch (const std::exception& Error)
		{
			std::cerr << "Cannot archive previous SDK outputs: " << Error.what() << '\n';
		}
		return;
	}
	const Workspace Publication(Parent);
	const auto Incoming = Publication.Root / "SDK";
	StageFiles::CopyTree(Stage, Incoming);
	SDKBundle::InspectSDK(Incoming);
	if (fs::exists(Path::FileSystemPath(Request.Output)))
	{
		throw std::runtime_error("A published SDK is immutable; choose a new versioned output directory.");
	}
	fs::rename(Path::FileSystemPath(Incoming), Path::FileSystemPath(Request.Output));
}
} // namespace Mod::SDKTool
