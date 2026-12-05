// Copyright (c) 2026 Nelaric Contributors
#include "HookSourceWriter.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Process/BuildProgress.h"
#include "ModSourceTool/src/Clang/CompilationDatabase.h"
#include "ModSourceTool/src/Clang/TranslationUnitParser.h"

#include <algorithm>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace Mod::SourceTool
{
namespace
{
using Mod::BuildTool::File;
using Mod::BuildTool::Path;

struct Edit
{
	std::size_t Begin;
	std::size_t End;
	std::string Replacement;
};

struct SourcePosition
{
	CXFile File = nullptr;
	unsigned Line = 0;
	unsigned Column = 0;
	unsigned Offset = 0;
};

SourcePosition SourceLocation(const Clang& Clang, CXSourceLocation Location)
{
	SourcePosition Position;
	Clang.clang_getSpellingLocation(Location, &Position.File, &Position.Line, &Position.Column, &Position.Offset);
	return Position;
}

std::vector<CXCursor> Children(const Clang& Clang, CXCursor Parent)
{
	std::vector<CXCursor> Result;
	Clang.clang_visitChildren(
	    Parent,
	    [](CXCursor Child, CXCursor, CXClientData Data)
	    {
		    static_cast<std::vector<CXCursor>*>(Data)->push_back(Child);
		    return CXChildVisit_Continue;
	    },
	    &Result);
	return Result;
}

struct SourceEdits
{
	const Clang& Compiler;
	const CXFile MainFile;
	const fs::path& Source;
	std::string_view Bytes;
	const std::map<std::string, std::string>& Dispatchers;
	std::set<std::string>& Found;
	std::vector<Edit> Edits;
	bool bValidateOnly;
	bool bSourceCopy = false;

	bool IsMainFile(CXFile File) const
	{
		return File && Compiler.clang_File_isEqual(File, MainFile);
	}

	void Visit(CXCursor Parent)
	{
		for (const auto Cursor : Children(Compiler, Parent))
		{
			if (!IsMainFile(SourceLocation(Compiler, Compiler.clang_getCursorLocation(Cursor)).File))
			{
				continue;
			}
			if (Cursor.kind == CXCursor_Namespace)
			{
				Visit(Cursor);
			}
			else if (!bValidateOnly && Cursor.kind == CXCursor_InclusionDirective)
			{
				RebaseLocalInclude(Cursor);
			}
			else if (Cursor.kind == CXCursor_CXXMethod && Compiler.clang_isCursorDefinition(Cursor))
			{
				const auto Usr = Compiler.String(Compiler.clang_getCursorUSR(Cursor));
				if (const auto Hook = Dispatchers.find(Usr); Hook != Dispatchers.end())
				{
					if (!Found.insert(Usr).second)
					{
						throw std::runtime_error("Automatic Hook has multiple C++ definitions: " + Usr);
					}
					WrapDefinition(Cursor, Hook->second);
				}
			}
		}
	}

	void RebaseLocalInclude(CXCursor Cursor)
	{
		const auto Name = Path::PathFromUtf8(Compiler.String(Compiler.clang_getCursorSpelling(Cursor)));
		if (Name.is_absolute() || !fs::is_regular_file(Source.parent_path() / Name))
		{
			return;
		}
		const auto Range = Compiler.clang_getCursorExtent(Cursor);
		const auto Begin = SourceLocation(Compiler, Compiler.clang_getRangeStart(Range));
		const auto End = SourceLocation(Compiler, Compiler.clang_getRangeEnd(Range));
		if (!IsMainFile(Begin.File) || !IsMainFile(End.File) || End.Offset > Bytes.size() || Begin.Offset >= End.Offset)
		{
			return;
		}
		const auto Text = Bytes.substr(Begin.Offset, End.Offset - Begin.Offset);
		const auto Quote = Text.find('"');
		if (Quote == Text.npos)
		{
			return;
		}
		const auto Close = Text.find('"', Quote + 1);
		if (Close != Text.npos && Text.substr(Quote + 1, Close - Quote - 1) == Path::PathToUtf8(Name))
		{
			Edits.push_back({Begin.Offset + Quote + 1, Begin.Offset + Close,
			                 Path::PathToUtf8(fs::canonical(Source.parent_path() / Name))});
		}
	}

	void WrapDefinition(CXCursor Cursor, const std::string& Dispatcher)
	{
		const auto Name = Compiler.String(Compiler.clang_getCursorSpelling(Cursor));
		const auto Fail = [&](CXCursor Where, std::string_view Reason)
		{
			const auto Location = SourceLocation(Compiler, Compiler.clang_getCursorLocation(Where));
			throw std::runtime_error(Path::PathToUtf8(Source) + "(" + std::to_string(Location.Line) + "," +
			                         std::to_string(Location.Column) + "): error: MOD_EXPORT_HOOK: " + Name + ": " +
			                         std::string(Reason));
		};
		const auto Nodes = Children(Compiler, Cursor);
		const auto Body = std::ranges::find(Nodes, CXCursor_CompoundStmt, &CXCursor::kind);
		if (Body == Nodes.end())
		{
			Fail(Cursor, "expected a directly written function body.");
		}
		const auto Range = Compiler.clang_getCursorExtent(*Body);
		const auto Begin = SourceLocation(Compiler, Compiler.clang_getRangeStart(Range));
		const auto End = SourceLocation(Compiler, Compiler.clang_getRangeEnd(Range));
		if (!IsMainFile(Begin.File) || !IsMainFile(End.File) || End.Offset > Bytes.size() ||
		    Begin.Offset >= End.Offset || Bytes[Begin.Offset] != '{' || Bytes[End.Offset - 1] != '}')
		{
			Fail(Cursor, "the function body must be written directly in its source file.");
		}
		const auto TypeSpelling = [&](CXType Type)
		{ return Compiler.String(Compiler.clang_getTypeSpelling(Compiler.clang_getCanonicalType(Type))); };
		std::string Inputs;
		std::string Parameters;
		const int Count = Compiler.clang_Cursor_getNumArguments(Cursor);
		std::set<std::string> Names;
		for (int Index = 0; Index < Count; ++Index)
		{
			Names.insert(
			    Compiler.String(Compiler.clang_getCursorSpelling(Compiler.clang_Cursor_getArgument(Cursor, Index))));
		}
		for (int Index = 0; Index < Count; ++Index)
		{
			const auto Parameter = Compiler.clang_Cursor_getArgument(Cursor, Index);
			const auto ParameterName = Compiler.String(Compiler.clang_getCursorSpelling(Parameter));
			const auto Type = TypeSpelling(Compiler.clang_getCursorType(Parameter));
			auto InputName = ParameterName;
			if (ParameterName.empty())
			{
				InputName = "UmfHookArgument" + std::to_string(Index);
				while (!Names.insert(InputName).second)
				{
					InputName += '_';
				}
				const auto ParameterRange = Compiler.clang_getCursorExtent(Parameter);
				const auto ParameterStart = SourceLocation(Compiler, Compiler.clang_getRangeStart(ParameterRange));
				const auto ParameterEnd = SourceLocation(Compiler, Compiler.clang_getRangeEnd(ParameterRange));
				if (!IsMainFile(ParameterStart.File) || !IsMainFile(ParameterEnd.File) ||
				    ParameterStart.Offset >= ParameterEnd.Offset || ParameterEnd.Offset > Begin.Offset)
				{
					Fail(Parameter, "the unnamed parameter must be declared directly in this definition.");
				}
				const auto ParameterText =
				    Bytes.substr(ParameterStart.Offset, ParameterEnd.Offset - ParameterStart.Offset);
				const auto Default = ParameterText.find('=');
				const auto InsertAt =
				    Default == ParameterText.npos ? ParameterEnd.Offset : ParameterStart.Offset + Default;
				Edits.push_back({InsertAt, InsertAt, " " + InputName + " "});
			}
			Inputs += ", " + InputName;
			if (!Parameters.empty())
			{
				Parameters += ", ";
			}
			Parameters += Type;
			if (!ParameterName.empty())
			{
				Parameters += " " + ParameterName;
			}
		}
		if (bValidateOnly)
		{
			return;
		}
		if (bSourceCopy)
		{
			// UHT has already read this header. Keep its physical lines, including later GENERATED_BODY calls.
			const auto Result = TypeSpelling(Compiler.clang_getCursorResultType(Cursor));
			Edits.push_back({Begin.Offset, End.Offset,
			                 "{ PRAGMA_DISABLE_SHADOW_VARIABLE_WARNINGS return UMF_SOURCE_HOOK_CALL(" + Dispatcher +
			                     ")(*this, [&](" + Parameters + ") -> " + Result + " " +
			                     std::string(Bytes.substr(Begin.Offset, End.Offset - Begin.Offset)) + Inputs +
			                     "); PRAGMA_ENABLE_SHADOW_VARIABLE_WARNINGS }"});
			return;
		}
		const auto PathText = Json(Path::PathToUtf8(Source)).dump();
		Edits.push_back({Begin.Offset, End.Offset,
		                 "{\n#if defined(PRAGMA_DISABLE_SHADOW_VARIABLE_WARNINGS)\n"
		                 "PRAGMA_DISABLE_SHADOW_VARIABLE_WARNINGS\n#endif\n    return " +
		                     Dispatcher + "(*this" + Inputs + ", [&](" + Parameters + ") -> " +
		                     TypeSpelling(Compiler.clang_getCursorResultType(Cursor)) + "\n#line " +
		                     std::to_string(Begin.Line) + " " + PathText + "\n" +
		                     std::string(Bytes.substr(Begin.Offset, End.Offset - Begin.Offset)) +
		                     "\n    );\n#if defined(PRAGMA_ENABLE_SHADOW_VARIABLE_WARNINGS)\n"
		                     "PRAGMA_ENABLE_SHADOW_VARIABLE_WARNINGS\n#endif\n}\n#line " +
		                     std::to_string(End.Line) + " " + PathText + "\n"});
	}
};

struct SourceCopy
{
	std::string Original;
	std::vector<Edit> Edits;
};

void CollectHookDefinitions(const Clang& Compiler, CXTranslationUnit Unit, const fs::path& Root,
                            const std::map<std::string, std::string>& Dispatchers,
                            std::map<std::string, std::pair<fs::path, unsigned>>& Definitions,
                            std::map<fs::path, SourceCopy>& Copies, bool bValidateOnly)
{
	std::map<fs::path, std::vector<CXCursor>> Files;
	std::function<void(CXCursor)> Visit = [&](CXCursor Parent)
	{
		for (const auto Cursor : Children(Compiler, Parent))
		{
			if (Cursor.kind != CXCursor_CXXMethod && Cursor.kind != CXCursor_Namespace &&
			    Cursor.kind != CXCursor_ClassDecl && Cursor.kind != CXCursor_StructDecl &&
			    Cursor.kind != CXCursor_ClassTemplate && Cursor.kind != CXCursor_LinkageSpec &&
			    Cursor.kind != CXCursor_UnexposedDecl)
			{
				continue;
			}
			const auto Location = SourceLocation(Compiler, Compiler.clang_getCursorLocation(Cursor));
			if (!Location.File)
			{
				continue;
			}
			const auto File =
			    Path::PathFromUtf8(Compiler.String(Compiler.clang_getFileName(Location.File))).lexically_normal();
			const auto Relative = File.lexically_relative(Root);
			if (Relative.empty() || *Relative.begin() == "..")
			{
				continue;
			}
			if (Cursor.kind != CXCursor_CXXMethod)
			{
				Visit(Cursor);
				continue;
			}
			if (!Compiler.clang_isCursorDefinition(Cursor))
			{
				continue;
			}
			const auto Usr = Compiler.String(Compiler.clang_getCursorUSR(Cursor));
			if (Dispatchers.contains(Usr))
			{
				const auto Source = fs::canonical(File);
				auto [Known, Inserted] = Definitions.try_emplace(Usr, Source, Location.Offset);
				if (Inserted)
				{
					Files[Source].push_back(Cursor);
				}
				else if (Known->second != std::pair{Source, Location.Offset})
				{
					throw std::runtime_error("Automatic Hook " + Dispatchers.at(Usr) +
					                         " has multiple C++ definitions: " + Path::PathToUtf8(Source));
				}
			}
		}
	};
	Visit(Compiler.clang_getTranslationUnitCursor(Unit));

	for (const auto& [Source, Cursors] : Files)
	{
		auto [Copy, Inserted] = Copies.try_emplace(Source);
		if (Inserted)
		{
			Copy->second.Original = File::ReadFile(Source);
		}
		std::set<std::string> Found;
		SourceEdits Work{Compiler,    SourceLocation(Compiler, Compiler.clang_getCursorLocation(Cursors.front())).File,
		                 Source,      Copy->second.Original,
		                 Dispatchers, Found,
		                 {},          bValidateOnly,
		                 true};
		for (const auto Cursor : Cursors)
		{
			Work.WrapDefinition(Cursor, Dispatchers.at(Compiler.String(Compiler.clang_getCursorUSR(Cursor))));
		}
		Copy->second.Edits.insert(Copy->second.Edits.end(), Work.Edits.begin(), Work.Edits.end());
	}
}
} // namespace

void HookSourceWriter::Rewrite(const fs::path& RequestFile, bool bValidateOnly)
{
	const auto Request = Json::parse(File::ReadFile(RequestFile));
	if (Request.value("format", "") != "UMF.HookSourceRequest" || Request.value("schemaVersion", 0) != 1)
	{
		throw std::runtime_error("Expected a UMF.HookSourceRequest v1 document.");
	}
	SourceRequest Options;
	Options.Database = Path::PathFromUtf8(Request.at("compilationDatabase").get<std::string>());
	Options.ResourceDir = Path::PathFromUtf8(Request.at("resourceDirectory").get<std::string>());
	Options.AnalysisArguments = Request.at("analysisArguments").get<std::vector<std::string>>();
	const Clang Compiler(Path::PathFromUtf8(Request.at("libclang").get<std::string>()));
	const std::unique_ptr<void, decltype(Compiler.clang_disposeIndex)> Index(Compiler.clang_createIndex(0, 0),
	                                                                         Compiler.clang_disposeIndex);
	Json Output = Json::array();
	const bool bSourceCopies = Request.value("stockSourceCopies", false);
	const auto& Modules = Request.at("modules");
	std::size_t Total = 0;
	for (const auto& Module : Modules)
	{
		Total += Module.at("sources").size();
	}
	Tools::BuildProgress Progress("ModSourceTool", Total);
	for (const auto& Module : Modules)
	{
		const auto Owner = Module.at("owner").get<std::string>();
		const auto Dispatchers = Module.at("dispatchers").get<std::map<std::string, std::string>>();
		std::set<std::string> Found;
		std::map<std::string, std::pair<fs::path, unsigned>> Definitions;
		std::map<fs::path, SourceCopy> Copies;
		std::set<fs::path> TranslationUnits;
		const bool bScanHeaderDefinitions = bSourceCopies || (bValidateOnly && Module.contains("root"));
		const auto Root =
		    bScanHeaderDefinitions ? Path::PathFromUtf8(Module.at("root").get<std::string>()) : fs::path{};
		for (const auto& Source : Module.at("sources"))
		{
			const auto SourceName = Source.get<std::string>();
			Options.Source = fs::canonical(Path::PathFromUtf8(SourceName));
			Progress.Advance(std::string(bValidateOnly ? "Validate Hooks in " : "Analyze Hooks in ") + Owner + "/" +
			                 Path::PathToUtf8(Options.Source.filename()));
			auto Bytes = File::ReadFile(Options.Source);
			const auto Command = CompilationDatabase::LoadCompileCommand(Compiler, Options);
			const auto Unit = TranslationUnitParser::ParseUnit(Compiler, Index.get(), Command, Options.Source);
			if (bScanHeaderDefinitions)
			{
				TranslationUnits.insert(Options.Source);
				CollectHookDefinitions(Compiler, Unit.get(), Root, Dispatchers, Definitions, Copies, bValidateOnly);
				continue;
			}
			SourceEdits Work{Compiler,
			                 Compiler.clang_getFile(Unit.get(), SourceName.c_str()),
			                 Options.Source,
			                 Bytes,
			                 Dispatchers,
			                 Found,
			                 {},
			                 bValidateOnly};
			const auto FoundBefore = Found.size();
			Work.Visit(Compiler.clang_getTranslationUnitCursor(Unit.get()));
			if (Found.size() == FoundBefore)
			{
				continue;
			}
			if (bValidateOnly)
			{
				if (Bytes != File::ReadFile(Options.Source))
				{
					throw std::runtime_error("Hook source changed during analysis: " + SourceName);
				}
				Output.push_back({{"owner", Owner}, {"source", SourceName}, {"original", Bytes}});
				continue;
			}
			const auto Original = Bytes;
			std::ranges::sort(Work.Edits, std::greater{}, &Edit::Begin);
			for (const auto& Edit : Work.Edits)
			{
				Bytes.replace(Edit.Begin, Edit.End - Edit.Begin, Edit.Replacement);
			}
			const std::size_t Start = Bytes.starts_with("\xef\xbb\xbf") ? 3 : 0;
			Bytes.insert(Start,
			             "#include \"" + Owner + ".modextensions.h\"\n#line 1 " + Json(SourceName).dump() + "\n");
			if (Original != File::ReadFile(Options.Source))
			{
				throw std::runtime_error("Hook source changed during analysis: " + SourceName);
			}
			Output.push_back({{"owner", Owner}, {"source", SourceName}, {"original", Original}, {"code", Bytes}});
		}
		for (const auto& [Usr, Dispatcher] : Dispatchers)
		{
			if (!Found.contains(Usr) && !Definitions.contains(Usr))
			{
				throw std::runtime_error(std::string(bScanHeaderDefinitions ? "Missing definition for "
				                                                            : "Missing out-of-line definition for ") +
				                         Dispatcher + " in " + Owner + " analysis translation units.");
			}
		}
		for (auto& [Source, Copy] : Copies)
		{
			if (Copy.Original != File::ReadFile(Source))
			{
				throw std::runtime_error("Hook source changed during analysis: " + Path::PathToUtf8(Source));
			}
			Json Record{{"owner", Owner},
			            {"source", Path::PathToUtf8(Source)},
			            {"header", !TranslationUnits.contains(Source)},
			            {"original", Copy.Original}};
			if (!bValidateOnly)
			{
				auto Code = Copy.Original;
				std::ranges::sort(Copy.Edits, std::greater{}, &Edit::Begin);
				for (const auto& Edit : Copy.Edits)
				{
					Code.replace(Edit.Begin, Edit.End - Edit.Begin, Edit.Replacement);
				}
				Record["code"] = std::move(Code);
			}
			Output.push_back(std::move(Record));
		}
	}
	std::cout << Output.dump() << '\n';
}
} // namespace Mod::SourceTool
