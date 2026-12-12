// Copyright (c) 2026 Nelaric Contributors
#include "UETargetReceipt.h"

#include "Host/Files/Path.h"

#include <filesystem>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

fs::path UETargetReceipt::UEProductPath(const fs::path& ProjectRoot, std::string_view Path)
{
	constexpr std::string_view ProjectPrefix = "$(ProjectDir)/";
	return Path.starts_with(ProjectPrefix) ? Path::ResolvePath(ProjectRoot, Path.substr(ProjectPrefix.size()))
	                                       : fs::path();
}
} // namespace Mod::BuildTool
