// Copyright (c) 2026 Nelaric Contributors
#include "TranslationUnitParser.h"

#include "Host/Files/Path.h"

#include <clang-c/Index.h>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

namespace Mod::SourceTool
{
namespace fs = std::filesystem;
Tools::ClangTranslationUnit TranslationUnitParser::ParseUnit(const Clang& Clang, const CompileCommand& Command,
                                                             const fs::path& Source)
{
	Tools::ClangTranslationUnit Unit(Clang.TranslationUnit, Command.Arguments,
	                                 CXTranslationUnit_DetailedPreprocessingRecord);
	if (Unit.ErrorCode() != CXError_Success || !Unit.Get())
	{
		throw std::runtime_error("Cannot parse " + Mod::BuildTool::Path::PathToUtf8(Source) +
		                         " with its compile command (Clang " + std::to_string(Unit.ErrorCode()) + ").");
	}
	for (unsigned I = 0; I < Clang.clang_getNumDiagnostics(Unit.Get()); ++I)
	{
		const std::unique_ptr<void, decltype(Clang.clang_disposeDiagnostic)> Diagnostic(
		    Clang.clang_getDiagnostic(Unit.Get(), I), Clang.clang_disposeDiagnostic);
		if (Clang.clang_getDiagnosticSeverity(Diagnostic.get()) >= CXDiagnostic_Error)
		{
			throw std::runtime_error(Clang.String(
			    Clang.clang_formatDiagnostic(Diagnostic.get(), Clang.clang_defaultDiagnosticDisplayOptions())));
		}
	}
	return Unit;
}
} // namespace Mod::SourceTool
