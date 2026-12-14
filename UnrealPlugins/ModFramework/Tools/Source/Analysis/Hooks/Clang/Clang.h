// Copyright (c) 2026 Nelaric Contributors
/** @file Clang.h
 * @brief Binds Hook analysis to the selected libclang library.
 * @details Part of ModTool's Hook analysis.
 */
#pragma once

#include "Analysis/ClangTranslationUnit.h"
#include "Host/SharedLibrary.h"

#include <clang-c/CXCompilationDatabase.h>
#include <clang-c/Index.h>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace Mod::SourceTool
{
/// Loads the libclang operations needed to find and rewrite Hooks.
class Clang
{
	/// Records the library selected for the clang.
	Platform::SharedLibrary Library;

	/** @brief Loads the name used by the clang.
	 * @param Name Name supplied for the current operation.
	 * @tparam Function Function type or value selected by the caller.
	 * @return Function result for load.
	 */
	template <typename Function> Function Load(const char* Name) const
	{
		if (!Library)
		{
			throw std::runtime_error("Cannot load the requested libclang library.");
		}
		const auto Symbol = Library.Find(Name);
		if (!Symbol)
		{
			throw std::runtime_error(std::string("libclang is missing ") + Name + ". Use LLVM 18 or later.");
		}
		return reinterpret_cast<Function>(Symbol);
	}

public:
	// LLVM keeps process-wide state. The standalone CLI leaves the DLL loaded until exit.
	/** @brief Initializes a clang for Hook source analysis.
	 * @param Path Filesystem path supplied as path for the clang.
	 */
	explicit Clang(const std::filesystem::path& Path);

	/** @brief Copies a libclang string and disposes the original CXString.
	 * @param Value Cx string supplied to the clang.
	 * @return Text result for string.
	 */
	std::string String(CXString Value) const;

/** @brief Loads a libclang entry point while constructing the Hook analyzer.
 * @param Name Name of the libclang entry point to resolve.
 */
#define UMF_SOURCE_CLANG(Name) decltype(&::Name) Name = Load<decltype(&::Name)>(#Name);
	UMF_SOURCE_CLANG(clang_getCString)
	UMF_SOURCE_CLANG(clang_disposeString)
	UMF_SOURCE_CLANG(clang_CompilationDatabase_fromDirectory)
	UMF_SOURCE_CLANG(clang_CompilationDatabase_dispose)
	UMF_SOURCE_CLANG(clang_CompilationDatabase_getAllCompileCommands)
	UMF_SOURCE_CLANG(clang_CompileCommands_dispose)
	UMF_SOURCE_CLANG(clang_CompileCommands_getSize)
	UMF_SOURCE_CLANG(clang_CompileCommands_getCommand)
	UMF_SOURCE_CLANG(clang_CompileCommand_getDirectory)
	UMF_SOURCE_CLANG(clang_CompileCommand_getFilename)
	UMF_SOURCE_CLANG(clang_CompileCommand_getNumArgs)
	UMF_SOURCE_CLANG(clang_CompileCommand_getArg)
	/// Entry points for translation units that borrow this library.
	Tools::ClangTranslationUnitApi TranslationUnit{
	    Load<decltype(&::clang_createIndex)>("clang_createIndex"),
	    Load<decltype(&::clang_disposeIndex)>("clang_disposeIndex"),
	    Load<decltype(&::clang_parseTranslationUnit2FullArgv)>("clang_parseTranslationUnit2FullArgv"),
	    Load<decltype(&::clang_disposeTranslationUnit)>("clang_disposeTranslationUnit")};
	UMF_SOURCE_CLANG(clang_getNumDiagnostics)
	UMF_SOURCE_CLANG(clang_getDiagnostic)
	UMF_SOURCE_CLANG(clang_getDiagnosticSeverity)
	UMF_SOURCE_CLANG(clang_formatDiagnostic)
	UMF_SOURCE_CLANG(clang_defaultDiagnosticDisplayOptions)
	UMF_SOURCE_CLANG(clang_disposeDiagnostic)
	UMF_SOURCE_CLANG(clang_getTranslationUnitCursor)
	UMF_SOURCE_CLANG(clang_visitChildren)
	UMF_SOURCE_CLANG(clang_getCursorLocation)
	UMF_SOURCE_CLANG(clang_getSpellingLocation)
	UMF_SOURCE_CLANG(clang_getFile)
	UMF_SOURCE_CLANG(clang_getFileName)
	UMF_SOURCE_CLANG(clang_File_isEqual)
	UMF_SOURCE_CLANG(clang_getCursorSpelling)
	UMF_SOURCE_CLANG(clang_getCursorUSR)
	UMF_SOURCE_CLANG(clang_Cursor_getNumArguments)
	UMF_SOURCE_CLANG(clang_Cursor_getArgument)
	UMF_SOURCE_CLANG(clang_isCursorDefinition)
	UMF_SOURCE_CLANG(clang_getCursorType)
	UMF_SOURCE_CLANG(clang_getCursorResultType)
	UMF_SOURCE_CLANG(clang_getCanonicalType)
	UMF_SOURCE_CLANG(clang_getTypeSpelling)
	UMF_SOURCE_CLANG(clang_getCursorExtent)
	UMF_SOURCE_CLANG(clang_getRangeStart)
	UMF_SOURCE_CLANG(clang_getRangeEnd)
#undef UMF_SOURCE_CLANG
};
} // namespace Mod::SourceTool
