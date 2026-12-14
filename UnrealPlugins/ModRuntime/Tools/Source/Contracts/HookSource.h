// Copyright (c) 2026 Nelaric Contributors
/** @file HookSource.h
 * @brief Defines the request and result records for Hook source analysis.
 * @details Part of ModTool's native tool contracts.
 */
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Mod::Tools
{
/// Authored source-analysis inputs owned by one UE module.
struct HookModuleRequest
{
	/// Module that owns the compilation inputs and generated wrappers.
	std::string Owner;
	/// Module root used when analysis must classify header definitions.
	std::optional<std::filesystem::path> Root;
	/// Translation units to analyze using the compilation database.
	std::vector<std::string> Sources;
	/// Generated dispatcher names keyed by the authored declaration key.
	std::map<std::string, std::string> Dispatchers;
};

/// Versioned inputs shared by the native build and source workflows.
struct HookSourceRequest
{
	/// Compilation database for the selected target variant.
	std::filesystem::path CompilationDatabase;
	/// Host libclang used for parsing.
	std::filesystem::path ClangLibrary;
	/// Clang builtin header directory matching the selected library.
	std::filesystem::path ResourceDirectory;
	/// Host project root, when supplied by the build workflow.
	std::filesystem::path ProjectRoot;
	/// Host target identity recorded for analysis.
	std::string Target;
	/// Extra compiler arguments applied while parsing source.
	std::vector<std::string> AnalysisArguments;
	/// Modules whose source definitions are eligible for analysis.
	std::vector<HookModuleRequest> Modules;
	/// Whether stock UBT consumes copies and needs header rewrites.
	bool bStockSourceCopies = false;
};

/// One generated record produced for a module's source or header.
struct HookSourceResult
{
	/// UE module that owns the input.
	std::string Owner;
	/// Source identity used by the consuming build workflow.
	std::string Source;
	/// Original source identity, which validation records may omit.
	std::string Original;
	/// Rewritten source contents when generation produced a replacement.
	std::optional<std::string> Code;
	/// Whether the record describes a header, when classified.
	std::optional<bool> Header;
};
} // namespace Mod::Tools
