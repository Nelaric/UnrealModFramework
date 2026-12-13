// Copyright (c) 2026 Nelaric Contributors
#include "ClangLibrary.h"

#include "Analysis/Declarations/Files/DiagnosticLocation.h"
#include "Analysis/Declarations/Files/Path.h"

#include <clang-c/Index.h>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

ClangLibrary::ClangLibrary(const fs::path& Path) : Library(Platform::SharedLibrary::Open(Path, "libclang"))
{
	if (!Library)
	{
		throw std::runtime_error("Cannot load libclang. Configure libclang for the locked analysis toolchain.");
	}
#define MHT_LOAD_CLANG_API(Entry, Name)                                                                                \
	Entry = reinterpret_cast<decltype(Entry)>(Library.Find(#Name));                                                    \
	if (!Entry)                                                                                                        \
	{                                                                                                                  \
		throw std::runtime_error("libclang is missing " #Name ". Require LLVM 18 or later.");                          \
	}
#define MHT_CLANG_API(Name) MHT_LOAD_CLANG_API(Name, Name)
	MHT_CLANG_API(clang_getCString)
	MHT_CLANG_API(clang_disposeString)
	MHT_CLANG_API(clang_getClangVersion)
	MHT_LOAD_CLANG_API(TranslationUnit.CreateIndex, clang_createIndex)
	MHT_LOAD_CLANG_API(TranslationUnit.DisposeIndex, clang_disposeIndex)
	MHT_LOAD_CLANG_API(TranslationUnit.Parse, clang_parseTranslationUnit2FullArgv)
	MHT_LOAD_CLANG_API(TranslationUnit.DisposeTranslationUnit, clang_disposeTranslationUnit)
	MHT_CLANG_API(clang_getTranslationUnitTargetInfo)
	MHT_CLANG_API(clang_TargetInfo_getTriple)
	MHT_CLANG_API(clang_TargetInfo_dispose)
	MHT_CLANG_API(clang_getTranslationUnitCursor)
	MHT_CLANG_API(clang_visitChildren)
	MHT_CLANG_API(clang_getCursorKind)
	MHT_CLANG_API(clang_getCursorSpelling)
	MHT_CLANG_API(clang_tokenize)
	MHT_CLANG_API(clang_annotateTokens)
	MHT_CLANG_API(clang_disposeTokens)
	MHT_CLANG_API(clang_getTokenKind)
	MHT_CLANG_API(clang_getTokenLocation)
	MHT_CLANG_API(clang_getTokenSpelling)
	MHT_CLANG_API(clang_getCursorUSR)
	MHT_CLANG_API(clang_getCanonicalCursor)
	MHT_CLANG_API(clang_getFile)
	MHT_CLANG_API(clang_getCursor)
	MHT_CLANG_API(clang_getCursorSemanticParent)
	MHT_CLANG_API(clang_getCursorDefinition)
	MHT_CLANG_API(clang_getCursorLocation)
	MHT_CLANG_API(clang_getExpansionLocation)
	MHT_CLANG_API(clang_getFileName)
	MHT_CLANG_API(clang_File_tryGetRealPathName)
	MHT_CLANG_API(clang_getCursorExtent)
	MHT_CLANG_API(clang_getLocationForOffset)
	MHT_CLANG_API(clang_getRange)
	MHT_CLANG_API(clang_getRangeStart)
	MHT_CLANG_API(clang_getRangeEnd)
	MHT_CLANG_API(clang_getCursorType)
	MHT_CLANG_API(clang_getCanonicalType)
	MHT_CLANG_API(clang_Type_getSizeOf)
	MHT_CLANG_API(clang_getTypeSpelling)
	MHT_CLANG_API(clang_getTypeDeclaration)
	MHT_CLANG_API(clang_getPointeeType)
	MHT_CLANG_API(clang_isConstQualifiedType)
	MHT_CLANG_API(clang_getCursorResultType)
	MHT_CLANG_API(clang_Cursor_getNumArguments)
	MHT_CLANG_API(clang_Cursor_getArgument)
	MHT_CLANG_API(clang_getCXXAccessSpecifier)
	MHT_CLANG_API(clang_CXXMethod_isStatic)
	MHT_CLANG_API(clang_CXXMethod_isConst)
	MHT_CLANG_API(clang_CXXMethod_isDefaulted)
	MHT_CLANG_API(clang_CXXMethod_isDeleted)
	MHT_CLANG_API(clang_Cursor_isVariadic)
	MHT_CLANG_API(clang_getExceptionSpecificationType)
	MHT_CLANG_API(clang_Type_getCXXRefQualifier)
	MHT_CLANG_API(clang_isCursorDefinition)
	MHT_CLANG_API(clang_getNumDiagnostics)
	MHT_CLANG_API(clang_getDiagnostic)
	MHT_CLANG_API(clang_getDiagnosticSeverity)
	MHT_CLANG_API(clang_getDiagnosticLocation)
	MHT_CLANG_API(clang_getPresumedLocation)
	MHT_CLANG_API(clang_formatDiagnostic)
	MHT_CLANG_API(clang_defaultDiagnosticDisplayOptions)
	MHT_CLANG_API(clang_disposeDiagnostic)
	MHT_CLANG_API(clang_getInclusions)
	MHT_CLANG_API(clang_getFileContents)
	MHT_CLANG_API(clang_getSkippedRanges)
	MHT_CLANG_API(clang_disposeSourceRangeList)
#undef MHT_CLANG_API
#undef MHT_LOAD_CLANG_API
}

std::string ClangLibrary::String(CXString Value) const
{
	const char* Text = clang_getCString(Value);
	const std::string Result = Text ? Text : "";
	clang_disposeString(Value);
	return Result;
}

std::string ClangLibrary::FormatDiagnostic(CXDiagnostic Diagnostic) const
{
	CXString File{};
	unsigned Line = 0;
	unsigned Column = 0;
	clang_getPresumedLocation(clang_getDiagnosticLocation(Diagnostic), &File, &Line, &Column);
	const std::string FileName = String(File);
	const unsigned Options =
	    clang_defaultDiagnosticDisplayOptions() & ~static_cast<unsigned>(CXDiagnostic_DisplaySourceLocation);
	const std::string Message = String(clang_formatDiagnostic(Diagnostic, Options));
	if (FileName.empty())
	{
		return Message;
	}
	return DiagnosticLocation::QuoteDiagnosticPath(Path::PathFromUtf8(FileName)) + ':' + std::to_string(Line) + ':' +
	       std::to_string(Column) + ": " + Message;
}
} // namespace Mod::HeaderTool
