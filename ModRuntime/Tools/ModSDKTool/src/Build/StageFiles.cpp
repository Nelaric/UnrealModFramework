// Copyright (c) 2026 Nelaric Contributors
#include "StageFiles.h"

#include "Common/Files/Path.h"

#include <filesystem>
#include <stdexcept>

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

void StageFiles::CopyFile(const fs::path& Source, const fs::path& Destination)
{
	fs::create_directories(Path::FileSystemPath(Destination.parent_path()));
	fs::copy_file(Path::FileSystemPath(Source), Path::FileSystemPath(Destination));
}

void StageFiles::CopyTree(const fs::path& Source, const fs::path& Destination)
{
	const auto NativeSource = Path::FileSystemPath(Source);
	if (!fs::is_directory(NativeSource))
	{
		throw std::runtime_error("Missing package directory: " + Mod::BuildTool::Path::PathToUtf8(Source));
	}
	for (const fs::directory_entry& Entry : fs::recursive_directory_iterator(NativeSource))
	{
		if (Entry.is_symlink())
		{
			throw std::runtime_error("SDK packages cannot contain symbolic links.");
		}
		if (Entry.is_regular_file())
		{
			CopyFile(Entry.path(), Destination / Entry.path().lexically_relative(NativeSource));
		}
	}
}
} // namespace Mod::SdkTool
