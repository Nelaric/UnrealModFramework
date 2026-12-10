// Copyright (c) 2026 Nelaric Contributors
#include "HeaderDocReport.h"

#include "Analysis/ClangTranslationUnit.h"
#include "Analysis/Declarations/Ast/AnalysisArguments.h"
#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Generation/GenerationInputReader.h"
#include "Host/Files/Path.h"

#include <clang-c/Index.h>
#include <exception>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Mod::HeaderTool
{
namespace
{
using Json = nlohmann::json;
using ToolPath = BuildTool::Path;

bool IsHeader(const fs::path& File)
{
	const auto Extension = File.extension();
	return Extension == ".h" || Extension == ".hpp" || Extension == ".hh" || Extension == ".hxx";
}

struct ScanUnit
{
	const ClangLibrary& Clang;
	CXTranslationUnit Unit;
	const fs::path& Directory;
	const fs::path& Root;
	const fs::path& CanonicalRoot;
	std::map<CXFile, std::string> Headers;
	Json Declarations = Json::array();
	std::exception_ptr Error = {};

	bool IncludeFrom(CXFile File, const fs::path& Native, const fs::path& PluginRoot)
	{
		if (!IsHeader(Native) || !ToolPath::IsInside(Native, PluginRoot))
		{
			return false;
		}
		auto Part = Native.begin();
		for (const auto& RootPart : PluginRoot)
		{
			if (!RootPart.empty())
			{
				++Part;
			}
		}
		fs::path Relative;
		for (; Part != Native.end(); ++Part)
		{
			Relative /= *Part;
		}
		Headers.emplace(File, ToolPath::PathToUtf8(Relative));
		return true;
	}

	void Include(CXFile File)
	{
		const auto Spelling = Clang.String(Clang.clang_getFileName(File));
		const auto Native = (Directory / ToolPath::PathFromUtf8(Spelling)).lexically_normal();
		if (IsHeader(Native) && !IncludeFrom(File, Native, Root) && !IncludeFrom(File, Native, CanonicalRoot))
		{
			const auto Real = Clang.String(Clang.clang_File_tryGetRealPathName(File));
			if (!Real.empty())
			{
				IncludeFrom(File, ToolPath::PathFromUtf8(Real).lexically_normal(), CanonicalRoot);
			}
		}
	}

	CXChildVisitResult Visit(CXCursor Cursor);
	Json Coverage() const;
	Json MacroParameters(CXCursor Cursor) const;
};

bool IsCallable(CXCursorKind Kind)
{
	return Kind == CXCursor_FunctionDecl || Kind == CXCursor_CXXMethod || Kind == CXCursor_FunctionTemplate ||
	       Kind == CXCursor_Constructor || Kind == CXCursor_Destructor || Kind == CXCursor_ConversionFunction;
}

bool HasDeclaration(const ClangLibrary& Clang, CXCursor Cursor)
{
	switch (Cursor.kind)
	{
	case CXCursor_StructDecl:
	case CXCursor_UnionDecl:
	case CXCursor_ClassDecl:
	case CXCursor_EnumDecl:
	case CXCursor_ClassTemplate:
	case CXCursor_ClassTemplatePartialSpecialization:
		return Clang.clang_isCursorDefinition(Cursor) != 0;
	case CXCursor_Namespace:
	case CXCursor_EnumConstantDecl:
	case CXCursor_FieldDecl:
	case CXCursor_VarDecl:
	case CXCursor_TypedefDecl:
	case CXCursor_TypeAliasTemplateDecl:
	case CXCursor_ConceptDecl:
	case CXCursor_MacroDefinition:
		return true;
	case CXCursor_TypeAliasDecl:
		return Clang.clang_getCursorSemanticParent(Cursor).kind != CXCursor_TypeAliasTemplateDecl;
	default:
		return IsCallable(Cursor.kind);
	}
}

struct Parameters
{
	const ClangLibrary& Clang;
	Json Names = Json::array();
	Json TemplateNames = Json::array();
	std::exception_ptr Error = {};
};

Parameters ReadParameters(const ClangLibrary& Clang, CXCursor Cursor)
{
	Parameters Result{Clang};
	Clang.clang_visitChildren(
	    Cursor,
	    [](CXCursor Child, CXCursor, CXClientData Data)
	    {
		    auto& State = *static_cast<Parameters*>(Data);
		    try
		    {
			    if (Child.kind == CXCursor_ParmDecl)
			    {
				    const auto Name = State.Clang.String(State.Clang.clang_getCursorSpelling(Child));
				    if (!Name.empty())
				    {
					    State.Names.push_back(Name);
				    }
			    }
			    else if (Child.kind == CXCursor_TemplateTypeParameter ||
			             Child.kind == CXCursor_NonTypeTemplateParameter ||
			             Child.kind == CXCursor_TemplateTemplateParameter)
			    {
				    const auto Name = State.Clang.String(State.Clang.clang_getCursorSpelling(Child));
				    if (!Name.empty())
				    {
					    State.TemplateNames.push_back(Name);
				    }
			    }
		    }
		    catch (...)
		    {
			    State.Error = std::current_exception();
			    return CXChildVisit_Break;
		    }
		    return CXChildVisit_Continue;
	    },
	    &Result);
	if (Result.Error)
	{
		std::rethrow_exception(Result.Error);
	}
	return Result;
}

Json ScanUnit::MacroParameters(CXCursor Cursor) const
{
	if (!Clang.clang_Cursor_isMacroFunctionLike(Cursor))
	{
		return nullptr;
	}
	CXToken* Tokens = nullptr;
	unsigned Count = 0;
	Clang.clang_tokenize(Unit, Clang.clang_getCursorExtent(Cursor), &Tokens, &Count);
	const auto Delete = [&](CXToken* Data) { Clang.clang_disposeTokens(Unit, Data, Count); };
	const std::unique_ptr<CXToken, decltype(Delete)> Guard(Tokens, Delete);
	Json Names = Json::array();
	// The first two tokens are the macro name and its opening parenthesis.
	for (unsigned Index = 2; Index < Count; ++Index)
	{
		const auto Token = Clang.String(Clang.clang_getTokenSpelling(Unit, Tokens[Index]));
		if (Token == ")")
		{
			break;
		}
		if (Token != "," && Token != "..." && Clang.clang_getTokenKind(Tokens[Index]) != CXToken_Comment)
		{
			Names.push_back(Token);
		}
	}
	return Names;
}

std::string QualifiedName(const ClangLibrary& Clang, CXCursor Cursor, std::string Name)
{
	for (CXCursor Parent = Clang.clang_getCursorSemanticParent(Cursor);
	     Parent.kind != CXCursor_TranslationUnit && Parent.kind != CXCursor_InvalidFile;
	     Parent = Clang.clang_getCursorSemanticParent(Parent))
	{
		const auto Scope = Clang.String(Clang.clang_getCursorSpelling(Parent));
		if (!Scope.empty())
		{
			Name = Scope + "::" + Name;
		}
	}
	return Name;
}

CXChildVisitResult ScanUnit::Visit(CXCursor Cursor)
{
	const auto Location = Clang.clang_getCursorLocation(Cursor);
	CXFile File = nullptr;
	unsigned Line = 0;
	unsigned Column = 0;
	Clang.clang_getExpansionLocation(Location, &File, &Line, &Column, nullptr);
	const auto Header = Headers.find(File);
	if (Header == Headers.end())
	{
		// A namespace may enclose an include from this plugin.
		return Cursor.kind == CXCursor_Namespace ? CXChildVisit_Recurse : CXChildVisit_Continue;
	}
	if (!HasDeclaration(Clang, Cursor))
	{
		return CXChildVisit_Recurse;
	}
	CXFile Spelling = nullptr;
	unsigned SpellingLine = 0;
	unsigned SpellingColumn = 0;
	Clang.clang_getSpellingLocation(Location, &Spelling, &SpellingLine, &SpellingColumn, nullptr);
	if (Spelling != File || SpellingLine != Line || SpellingColumn != Column)
	{
		return CXChildVisit_Recurse;
	}
	const auto Name = Clang.String(Clang.clang_getCursorSpelling(Cursor));
	if (Name.empty())
	{
		return CXChildVisit_Recurse;
	}
	const bool bMacro = Cursor.kind == CXCursor_MacroDefinition;
	const bool bCallable = IsCallable(Cursor.kind);
	const auto Signature = ReadParameters(Clang, Cursor);
	Json Returns = bCallable ? Json(false) : Json(nullptr);
	if (bCallable && Cursor.kind != CXCursor_Constructor && Cursor.kind != CXCursor_Destructor)
	{
		const CXType Type = Clang.clang_getCanonicalType(Clang.clang_getCursorResultType(Cursor));
		Returns = nullptr;
		if (Type.kind != CXType_Invalid && Type.kind != CXType_Auto && Type.kind != CXType_Unexposed &&
		    Type.kind != CXType_Dependent)
		{
			Returns = Type.kind != CXType_Void;
		}
	}
	std::string Doc;
	CXFile CommentFile = nullptr;
	Clang.clang_getExpansionLocation(Clang.clang_getRangeStart(Clang.clang_Cursor_getCommentRange(Cursor)),
	                                 &CommentFile, nullptr, nullptr, nullptr);
	if (CommentFile == File)
	{
		Doc = Clang.String(Clang.clang_Cursor_getRawCommentText(Cursor));
	}
	Declarations.push_back({{"file", Header->second},
	                        {"line", Line},
	                        {"column", Column},
	                        {"usr", Clang.String(Clang.clang_getCursorUSR(Cursor))},
	                        {"name", bMacro ? Name : QualifiedName(Clang, Cursor, Name)},
	                        {"display", Clang.String(Clang.clang_getCursorDisplayName(Cursor))},
	                        {"macro", bMacro},
	                        {"parameters", bMacro      ? MacroParameters(Cursor)
	                                       : bCallable ? Signature.Names
	                                                   : Json(nullptr)},
	                        {"templateParameters", Signature.TemplateNames},
	                        {"returnsValue", Returns},
	                        {"comment", Doc}});
	return CXChildVisit_Recurse;
}

Json ScanUnit::Coverage() const
{
	Json Result = Json::array();
	for (const auto& [File, Name] : Headers)
	{
		Json Skipped = Json::array();
		if (auto* Ranges = Clang.clang_getSkippedRanges(Unit, File))
		{
			const std::unique_ptr<CXSourceRangeList, decltype(Clang.clang_disposeSourceRangeList)> Guard(
			    Ranges, Clang.clang_disposeSourceRangeList);
			for (unsigned Index = 0; Index < Ranges->count; ++Index)
			{
				unsigned First = 0;
				unsigned Last = 0;
				Clang.clang_getExpansionLocation(Clang.clang_getRangeStart(Ranges->ranges[Index]), nullptr, &First,
				                                 nullptr, nullptr);
				Clang.clang_getExpansionLocation(Clang.clang_getRangeEnd(Ranges->ranges[Index]), nullptr, &Last,
				                                 nullptr, nullptr);
				if (First && Last >= First)
				{
					Skipped.push_back({First, Last});
				}
			}
		}
		Result.push_back({{"file", Name}, {"skipped", Skipped}});
	}
	return Result;
}

bool HasErrors(const ClangLibrary& Clang, CXTranslationUnit Unit)
{
	bool bHasErrors = false;
	for (unsigned Index = 0; Index < Clang.clang_getNumDiagnostics(Unit); ++Index)
	{
		const auto Diagnostic = Clang.clang_getDiagnostic(Unit, Index);
		bHasErrors |= Clang.clang_getDiagnosticSeverity(Diagnostic) >= CXDiagnostic_Error;
		Clang.clang_disposeDiagnostic(Diagnostic);
	}
	return bHasErrors;
}

Json ScanCommand(const ClangLibrary& Clang, const GenerationInput& Input, const fs::path& Root,
                 const fs::path& CanonicalRoot, const Json& Entry)
{
	const auto Directory = ToolPath::PathFromUtf8(Entry.at("directory").get<std::string>());
	const auto Source = ToolPath::ResolvePath(Directory, Entry.at("file").get<std::string>());
	const auto Arguments = Entry.contains("arguments")
	                           ? Entry.at("arguments").get<std::vector<std::string>>()
	                           : AnalysisArguments::SplitArguments(Entry.at("command").get<std::string>());
	const auto Command = AnalysisArguments::AnalysisCommand(Arguments, Directory, Source, Input);
	const Tools::ClangTranslationUnit Tu(
	    Clang, Command.Arguments, CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_DetailedPreprocessingRecord);
	const auto Unit = Tu.Get();
	const auto Name = ToolPath::PathToUtf8(Source.filename());
	if (!Unit || Tu.ErrorCode() != CXError_Success || HasErrors(Clang, Unit))
	{
		return {{"unit", Name}, {"status", "parse-error"}};
	}
	ScanUnit State{Clang, Unit, Directory, Root, CanonicalRoot, {}, Json::array(), {}};
	Clang.clang_getInclusions(
	    Unit,
	    [](CXFile File, CXSourceLocation*, unsigned, CXClientData Data)
	    {
		    auto& Scan = *static_cast<ScanUnit*>(Data);
		    if (Scan.Error)
		    {
			    return;
		    }
		    try
		    {
			    Scan.Include(File);
		    }
		    catch (...)
		    {
			    Scan.Error = std::current_exception();
		    }
	    },
	    &State);
	if (State.Error)
	{
		std::rethrow_exception(State.Error);
	}
	Clang.clang_visitChildren(
	    Clang.clang_getTranslationUnitCursor(Unit),
	    [](CXCursor Cursor, CXCursor, CXClientData Data)
	    {
		    auto& Scan = *static_cast<ScanUnit*>(Data);
		    try
		    {
			    return Scan.Visit(Cursor);
		    }
		    catch (...)
		    {
			    Scan.Error = std::current_exception();
			    return CXChildVisit_Break;
		    }
	    },
	    &State);
	if (State.Error)
	{
		std::rethrow_exception(State.Error);
	}
	return {{"unit", Name},
	        {"status", "parsed"},
	        {"headers", State.Coverage()},
	        {"declarations", std::move(State.Declarations)}};
}
} // namespace

Json HeaderDocReport::Scan(const fs::path& RequestFile, const fs::path& PluginRoot)
{
	const auto Request = Json::parse(TextFile::ReadTextFile(RequestFile));
	if (Request.value("format", "") != "UMF.ModHeaderGenerationRequest" || Request.value("schemaVersion", 0) != 1)
	{
		throw std::runtime_error("Expected a UHT generation request for the header documentation report.");
	}
	const auto RequestRoot = fs::absolute(RequestFile).parent_path();
	const auto Input = GenerationInputReader::LoadGenerationInput(
	    ToolPath::ResolvePath(RequestRoot, Request.at("buildInput").get<std::string>()));
	const auto Library = Request.value("libclang", "");
	const ClangLibrary Clang(Library.empty() ? fs::path{} : ToolPath::ResolvePath(RequestRoot, Library));
	const auto Root = fs::absolute(PluginRoot).lexically_normal();
	const auto CanonicalRoot = fs::canonical(PluginRoot);
	const auto Database = Json::parse(TextFile::ReadTextFile(Input.Database));
	if (!Database.is_array())
	{
		throw std::runtime_error("Expected a UBT compilation database.");
	}
	Json Units = Json::array();
	for (const auto& Entry : Database)
	{
		try
		{
			Units.push_back(ScanCommand(Clang, Input, Root, CanonicalRoot, Entry));
		}
		catch (const std::exception&)
		{
			const auto Name =
			    Entry.is_object() && Entry.contains("file") && Entry["file"].is_string()
			        ? ToolPath::PathToUtf8(ToolPath::PathFromUtf8(Entry["file"].get<std::string>()).filename())
			        : std::string();
			Units.push_back({{"unit", Name}, {"status", "invalid-command"}});
		}
	}
	return {{"format", "UMF.HeaderDocScan"},
	        {"schemaVersion", 1},
	        {"target", Input.Target},
	        {"platform", Input.Platform},
	        {"architecture", Input.Architecture},
	        {"configuration", Input.Configuration},
	        {"units", std::move(Units)}};
}
} // namespace Mod::HeaderTool
