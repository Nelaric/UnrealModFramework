// Copyright (c) 2026 Nelaric Contributors
/** @file TranslationUnitParser.h
 * @brief Parses the compiler context used to analyze a Hook site.
 * @details Part of ModTool's Hook analysis.
 */
#pragma once

#include "Analysis/ClangTranslationUnit.h"
#include "Analysis/Hooks/Clang/Clang.h"
#include "Analysis/Hooks/Clang/CompileCommand.h"

#include <clang-c/Index.h>
#include <filesystem>

namespace Mod::SourceTool
{
namespace fs = std::filesystem;

/// Parses the compiler context used to analyze a Hook site.
class TranslationUnitParser
{
public:
	/**
	 * @brief Parses one Hook translation unit and throws on compiler errors.
	 * @pre Keep the libclang library loaded for the lifetime of the result.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Command Command supplied for the current operation.
	 * @param Source Filesystem path supplied as source for the translation unit
	 * parser.
	 * @return Clang translation unit result for unit.
	 */
	static Tools::ClangTranslationUnit ParseUnit(const Clang& Clang, const CompileCommand& Command,
	                                             const fs::path& Source);
};
} // namespace Mod::SourceTool
