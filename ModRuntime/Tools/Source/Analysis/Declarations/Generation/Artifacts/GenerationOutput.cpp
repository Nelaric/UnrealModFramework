// Copyright (c) 2026 Nelaric Contributors
#include "GenerationOutput.h"

#include "Contracts/ArtifactProtocol.h"
#include "Execution/WorkflowPlan.h"
#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Generation/Artifacts/OutputFiles.h"
#include "Analysis/Declarations/Generation/Artifacts/OutputPaths.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

void GenerationOutput::PublishGeneratedFiles(const fs::path& Directory, const std::map<std::string, std::string>& Files,
                                             const std::string& ManifestName)
{
	const fs::path Root = OutputPaths::CanonicalFileSystemPath(fs::absolute(Directory));
	fs::create_directories(Root);
	const auto LockFile = OutputPaths::CheckedPath(Root, ".mht.lock");
	const Mod::BuildTool::BuildLock Lock(LockFile, "");
	std::vector<fs::path> Stale, Directories;
	for (const char* Name : {"SDK", "Host", "Client", "Contract", "Diagnostics"})
	{
		const fs::path Managed = OutputPaths::CheckedPath(Root, Name);
		if (!fs::exists(Managed))
		{
			continue;
		}
		Directories.push_back(Managed);
		for (const auto& Entry : fs::recursive_directory_iterator(Managed))
		{
			const fs::path Relative = Entry.path().lexically_relative(Root);
			OutputPaths::CheckedPath(Root, Relative);
			if (Entry.is_symlink())
			{
				throw std::runtime_error("Generated output directories cannot contain symbolic links.");
			}
			if (Entry.is_directory())
			{
				Directories.push_back(Entry.path());
			}
			else if (Entry.is_regular_file() &&
			         std::none_of(Files.begin(), Files.end(), [&](const auto& File)
			                      { return OutputPaths::SamePart(Relative, Path::PathFromUtf8(File.first)); }))
			{
				Stale.push_back(Entry.path());
			}
		}
	}
	for (const auto& Entry : fs::directory_iterator(Root))
	{
		if (Entry.is_regular_file() && Entry.path().filename() != Path::PathFromUtf8(ManifestName) &&
		    Path::PathToUtf8(Entry.path().filename()).ends_with(".generated-artifacts.json"))
		{
			const auto Previous = nlohmann::json::parse(TextFile::ReadTextFile(Entry.path()), nullptr, false);
			if (Previous.is_object() &&
			    (Previous.value("format", "") == Tools::ArtifactProtocol::GeneratedArtifacts.Name ||
			     Previous.value("format", "") == "UMF.UbtHostArtifacts") &&
			    Previous.value("outputLayout", "") == "Flat")
			{
				Stale.push_back(OutputPaths::CheckedPath(Root, Entry.path().filename()));
			}
		}
	}
	struct OutputFile
	{
		std::string_view Name;
		const std::string& Contents;
		fs::path Destination;
	};
	std::vector<OutputFile> Outputs;
	for (const auto& [Name, Contents] : Files)
	{
		Outputs.push_back({Name, Contents, OutputPaths::CheckedPath(Root, Path::PathFromUtf8(Name))});
	}
	const auto Changed = Tools::CollectTasks(Outputs.size(), Tools::TaskResource::CPU,
	                                         [&](std::size_t Index)
	                                         {
		                                         const auto& [Name, Contents, Destination] = Outputs[Index];
		                                         return !fs::is_regular_file(Destination) ||
		                                                TextFile::ReadTextFile(Destination) != Contents;
	                                         });
	if (Stale.empty() && std::ranges::none_of(Changed, [](bool bChanged) { return bChanged; }))
	{
		return;
	}
	const auto Unique = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
	const fs::path Staging = OutputPaths::CheckedPath(Root, ".mht-tmp-" + Unique);
	if (!fs::create_directory(Staging))
	{
		throw std::runtime_error("Cannot create MHT temporary output directory.");
	}
	try
	{
		const auto Manifest = std::ranges::find(Outputs, ManifestName, &OutputFile::Name);
		if (Manifest == Outputs.end())
		{
			throw std::logic_error("Generated output is missing its manifest.");
		}
		const auto Staged = Tools::CollectTasks(Outputs.size(), Tools::TaskResource::CPU,
		                                        [&](std::size_t Index)
		                                        {
			                                        const auto& [Name, Contents, Destination] = Outputs[Index];
			                                        if (!Changed[Index] && Name != ManifestName)
			                                        {
				                                        return fs::path{};
			                                        }
			                                        const auto File = Staging / std::to_string(Index);
			                                        OutputFiles::Write(File, Contents);
			                                        return File;
		                                        });
		// INVARIANT: Invalidate the manifest before changing fixed outputs.
		// Readers must wait for the final manifest before using the new set.
		auto Pending = nlohmann::json::parse(Files.at(ManifestName));
		Pending["status"] = "Generating";
		OutputFiles::Write(Staging / "Pending.json", Pending.dump(2) + '\n');
		Mod::BuildTool::File::ReplaceFileAtomically(Staging / "Pending.json", Manifest->Destination);
		Tools::CollectTasks(Outputs.size(), Tools::TaskResource::CPU,
		                    [&](std::size_t Index)
		                    {
			                    const auto& [Name, Contents, Destination] = Outputs[Index];
			                    if (Name != ManifestName && !Staged[Index].empty())
			                    {
				                    fs::create_directories(Destination.parent_path());
				                    Mod::BuildTool::File::ReplaceFileAtomically(Staged[Index], Destination);
			                    }
			                    return true;
		                    });
		for (const fs::path& File : Stale)
		{
			fs::remove(OutputPaths::CheckedPath(Root, File.lexically_relative(Root)));
		}
		std::sort(Directories.begin(), Directories.end(), [](const fs::path& Left, const fs::path& Right)
		          { return std::distance(Left.begin(), Left.end()) > std::distance(Right.begin(), Right.end()); });
		for (const fs::path& StaleDirectory : Directories)
		{
			const fs::path Path = OutputPaths::CheckedPath(Root, StaleDirectory.lexically_relative(Root));
			if (fs::is_empty(Path))
			{
				fs::remove(Path);
			}
		}
		Mod::BuildTool::File::ReplaceFileAtomically(Staged[std::distance(Outputs.begin(), Manifest)],
		                                            Manifest->Destination);
	}
	catch (...)
	{
		std::error_code Ignored;
		fs::remove_all(OutputPaths::CheckedPath(Root, Staging.filename()), Ignored);
		throw;
	}
	fs::remove_all(OutputPaths::CheckedPath(Root, Staging.filename()));
}
} // namespace Mod::HeaderTool
