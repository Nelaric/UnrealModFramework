// Copyright (c) 2026 Nelaric Contributors
#include "BundlePublisher.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "SDK/Manifest/JsonDocument.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::File;
using Mod::BuildTool::Path;

namespace
{
constexpr char RecoveryFormat[] = "UMF.ModSDKRecovery";

void RequireDirectDirectory(const fs::path& Directory)
{
	if (!fs::is_directory(fs::symlink_status(Directory)) ||
	    !Mod::BuildTool::Path::SamePath(fs::canonical(Directory),
	                                    fs::canonical(Directory.parent_path()) / Directory.filename()))
	{
		throw std::runtime_error("The SDK directory is redirected or is not a directory: " +
		                         Path::PathToUtf8(Directory));
	}
}

std::vector<fs::path> ListFiles(const fs::path& Directory)
{
	std::vector<fs::path> Files;
	for (const auto& Entry : fs::recursive_directory_iterator(Directory))
	{
		const auto Status = Entry.symlink_status();
		if (fs::is_directory(Status))
		{
			RequireDirectDirectory(Entry.path());
		}
		else if (fs::is_regular_file(Status))
		{
			Files.push_back(Entry.path().lexically_relative(Directory));
		}
		else
		{
			throw std::runtime_error("An SDK directory contains an unsupported entry: " +
			                         Path::PathToUtf8(Entry.path()));
		}
	}
	return Files;
}

void MoveFile(const fs::path& Source, const fs::path& Destination)
{
	fs::create_directories(Destination.parent_path());
	if (fs::exists(fs::symlink_status(Destination)))
	{
		throw std::runtime_error("Cannot overwrite a file during SDK recovery: " + Path::PathToUtf8(Destination));
	}
	fs::rename(Source, Destination);
}

void WriteJournal(const fs::path& Path, const Json& Journal)
{
	File::WriteFileAtomically(Path, Journal.dump(2) + '\n');
}

void Recover(const fs::path& Bundle, const fs::path& Backup)
{
	if (!fs::exists(fs::symlink_status(Backup)))
	{
		return;
	}
	RequireDirectDirectory(Backup);
	if (fs::is_empty(Backup))
	{
		fs::remove(Backup);
		return;
	}
	const auto JournalFile = Backup / "Recovery.json";
	if (!fs::is_regular_file(fs::symlink_status(JournalFile)))
	{
		throw std::runtime_error("Missing SDK recovery record: " + Path::PathToUtf8(JournalFile));
	}
	auto Journal = JsonDocument::ReadJson(JournalFile);
	JsonDocument::RequireFormat(Journal, RecoveryFormat, {1});
	if (JsonDocument::Text(Journal, "pluginName") != Path::PathToUtf8(Bundle.filename()))
	{
		throw std::runtime_error("The SDK recovery record belongs to a different plugin.");
	}
	const auto PreviousFiles = Backup / "Files";
	const bool bHasFiles = fs::exists(fs::symlink_status(PreviousFiles));
	if (bHasFiles)
	{
		RequireDirectDirectory(PreviousFiles);
	}
	const auto Stage = JsonDocument::Text(Journal, "stage");
	// Only a manifest written after the build can commit a refresh.
	const bool bCompleted = Stage == "Building" && fs::is_regular_file(fs::symlink_status(Bundle / "Manifest.json"));
	if (!bCompleted)
	{
		RequireDirectDirectory(Bundle);
		auto Files = ListFiles(Bundle);
		if (Stage == "Building")
		{
			// Remove any publication marker before removing files it describes.
			std::stable_partition(Files.begin(), Files.end(),
			                      [](const fs::path& File) { return File == "Manifest.json"; });
			for (const auto& File : Files)
			{
				fs::remove(Bundle / File);
			}
			Journal["stage"] = "Restoring";
			WriteJournal(JournalFile, Journal);
		}
		else if (Stage != "BackingUp" && Stage != "Restoring")
		{
			throw std::runtime_error("Unknown SDK recovery stage: " + Stage);
		}
		if (bHasFiles)
		{
			auto Stored = ListFiles(PreviousFiles);
			// Restore the manifest once the rest of the previous SDK is back in place.
			std::stable_partition(Stored.begin(), Stored.end(),
			                      [](const fs::path& File) { return File != "Manifest.json"; });
			for (const auto& File : Stored)
			{
				MoveFile(PreviousFiles / File, Bundle / File);
			}
		}
	}
	if (bHasFiles)
	{
		fs::remove_all(PreviousFiles);
	}
	fs::remove(JournalFile);
	fs::remove(Backup);
}
} // namespace

Json BundlePublisher::BuildCurrent(const fs::path& Output, const std::function<Json()>& Build)
{
	const auto Bundle = Path::FileSystemPath(Output);
	const auto Platform = Bundle.parent_path();
	fs::create_directories(Platform);
	RequireDirectDirectory(Platform);
	const auto Plugin = Path::PathToUtf8(Bundle.filename());
	const auto Backup = Platform / Path::PathFromUtf8("." + Plugin + ".sdk-recovery");
	fs::create_directory(Bundle);
	RequireDirectDirectory(Bundle);
	Recover(Bundle, Backup);
	auto Previous = ListFiles(Bundle);
	if (!Previous.empty())
	{
		const auto Manifest = Bundle / "Manifest.json";
		if (!fs::is_regular_file(fs::symlink_status(Manifest)))
		{
			throw std::runtime_error("Cannot rebuild in a directory with unrelated files: " + Path::PathToUtf8(Bundle));
		}
		const auto Existing = JsonDocument::ReadJson(Manifest);
		JsonDocument::RequireFormat(Existing, "UMF.ModSdkBundle", {5});
		if (Existing.value("publication", "") != "Current" || Existing.value("pluginName", "") != Plugin)
		{
			throw std::runtime_error("Cannot rebuild a directory owned by another SDK: " + Path::PathToUtf8(Bundle));
		}
		std::stable_partition(Previous.begin(), Previous.end(),
		                      [](const fs::path& File) { return File == "Manifest.json"; });
	}

	Json Journal = {{"format", RecoveryFormat}, {"schemaVersion", 1}, {"pluginName", Plugin}, {"stage", "BackingUp"}};
	const auto JournalFile = Backup / "Recovery.json";
	if (!fs::create_directory(Backup))
	{
		throw std::runtime_error("Cannot reserve the SDK recovery directory: " + Path::PathToUtf8(Backup));
	}
	RequireDirectDirectory(Backup);

	Json Result;
	try
	{
		WriteJournal(JournalFile, Journal);
		for (const auto& File : Previous)
		{
			MoveFile(Bundle / File, Backup / "Files" / File);
		}
		Journal["stage"] = "Building";
		WriteJournal(JournalFile, Journal);
		Result = Build();
	}
	catch (...)
	{
		try
		{
			Recover(Bundle, Backup);
		}
		catch (const std::exception& Error)
		{
			std::cerr << "Cannot restore SDK files from " << Path::PathToUtf8(Backup) << ": " << Error.what() << '\n';
		}
		throw;
	}
	try
	{
		Recover(Bundle, Backup);
	}
	catch (const std::exception& Error)
	{
		std::cerr << "Cannot remove SDK recovery files from " << Path::PathToUtf8(Backup) << ": " << Error.what()
		          << '\n';
	}
	return Result;
}
} // namespace Mod::SDKTool
