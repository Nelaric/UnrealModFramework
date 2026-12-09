// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Mod::Tools
{
struct HookModuleRequest
{
	std::string Owner;
	std::optional<std::filesystem::path> Root;
	std::vector<std::string> Sources;
	std::map<std::string, std::string> Dispatchers;
};

struct HookSourceRequest
{
	std::filesystem::path CompilationDatabase;
	std::filesystem::path ClangLibrary;
	std::filesystem::path ResourceDirectory;
	std::filesystem::path ProjectRoot;
	std::string Target;
	std::vector<std::string> AnalysisArguments;
	std::vector<HookModuleRequest> Modules;
	bool bStockSourceCopies = false;
};

struct HookSourceResult
{
	std::string Owner;
	std::string Source;
	std::string Original;
	std::optional<std::string> Code;
	std::optional<bool> Header;
};
} // namespace Mod::Tools
