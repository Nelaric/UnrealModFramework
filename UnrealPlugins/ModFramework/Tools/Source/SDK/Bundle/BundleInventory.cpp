// Copyright (c) 2026 Nelaric Contributors
#include "BundleInventory.h"

#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "Execution/WorkflowPlan.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

Json BundleInventory::Inventory(const fs::path& Root)
{
	std::map<std::string, fs::path> Files;
	const auto NativeRoot = Mod::BuildTool::Path::FileSystemPath(Root);
	for (const fs::directory_entry& Entry : fs::recursive_directory_iterator(NativeRoot))
	{
		if (Entry.is_symlink() || (Entry.is_directory() && Mod::BuildTool::Path::IsDirectoryLink(Entry.path())))
		{
			throw std::runtime_error("SDK bundles cannot contain symbolic links.");
		}
		if (Entry.is_regular_file() && Entry.path() != NativeRoot / "Manifest.json")
		{
			const std::string Relative = Mod::BuildTool::Path::PathToUtf8(Entry.path().lexically_relative(NativeRoot));
			if (!Files.emplace(Relative, Entry.path()).second)
			{
				throw std::runtime_error("Duplicate bundle inventory path.");
			}
		}
	}
	std::vector<decltype(Files)::const_iterator> Entries;
	for (auto Entry = Files.cbegin(); Entry != Files.cend(); ++Entry)
	{
		Entries.push_back(Entry);
	}
	return Json(Tools::CollectTasks(Entries.size(), Tools::TaskResource::CPU,
	                                [&](std::size_t Index)
	                                {
		                                const auto& [Name, File] = *Entries[Index];
		                                return Json{{"path", Name},
		                                            {"contentHash", Mod::BuildTool::Hash::HashFile(File)}};
	                                }));
}
} // namespace Mod::SDKTool
