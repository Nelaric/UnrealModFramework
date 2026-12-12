// Copyright (c) 2026 Nelaric Contributors
#include "HookSourceWriter.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Process/BuildProgress.h"
#include "Contracts/HookProtocol.h"
#include "Execution/WorkflowPlan.h"
#include "Analysis/Hooks/Clang/CompilationDatabase.h"
#include "Analysis/Hooks/Clang/TranslationUnitParser.h"

#include <algorithm>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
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

struct HookDefinition
{
	std::string Usr;
	fs::path Source;
	unsigned Offset;
	std::vector<Edit> Edits;
};

struct HookUnitAnalysis
{
	fs::path Unit;
	std::set<std::string> Found;
	std::vector<HookDefinition> Definitions;
	std::map<fs::path, std::string> Originals;
	std::optional<Tools::HookSourceResult> Rewritten;
};

void CollectHookDefinitions(const Clang& Compiler, CXTranslationUnit Unit, const fs::path& Root,
                            const std::map<std::string, std::string>& Dispatchers, HookUnitAnalysis& Result,
                            bool bValidateOnly)
{
	std::map<std::string, std::size_t> Seen;
	std::map<fs::path, std::vector<std::pair<CXCursor, std::size_t>>> Files;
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
			if (!Dispatchers.contains(Usr))
			{
				continue;
			}
			const auto Source = fs::canonical(File);
			const auto [Known, Inserted] = Seen.try_emplace(Usr, Result.Definitions.size());
			if (Inserted)
			{
				Files[Source].emplace_back(Cursor, Result.Definitions.size());
				Result.Definitions.push_back({Usr, Source, Location.Offset, {}});
				continue;
			}
			const auto& Previous = Result.Definitions[Known->second];
			if (Previous.Source != Source || Previous.Offset != Location.Offset)
			{
				throw std::runtime_error("Automatic Hook " + Dispatchers.at(Usr) +
				                         " has multiple C++ definitions: " + Path::PathToUtf8(Source));
			}
		}
	};
	Visit(Compiler.clang_getTranslationUnitCursor(Unit));

	for (const auto& [Source, Cursors] : Files)
	{
		const auto& Original = Result.Originals.emplace(Source, File::ReadFile(Source)).first->second;
		for (const auto& [Cursor, Index] : Cursors)
		{
			auto& Definition = Result.Definitions[Index];
			SourceEdits Work{Compiler,    SourceLocation(Compiler, Compiler.clang_getCursorLocation(Cursor)).File,
			                 Source,      Original,
			                 Dispatchers, Result.Found,
			                 {},          bValidateOnly,
			                 true};
			Work.WrapDefinition(Cursor, Dispatchers.at(Definition.Usr));
			Definition.Edits = std::move(Work.Edits);
		}
	}
}

std::string RewriteBytes(std::string Bytes, std::vector<Edit>& Edits)
{
	std::ranges::sort(Edits, std::greater{}, &Edit::Begin);
	for (const auto& Edit : Edits)
	{
		Bytes.replace(Edit.Begin, Edit.End - Edit.Begin, Edit.Replacement);
	}
	return Bytes;
}

HookUnitAnalysis AnalyzeUnit(const Clang& Compiler, const Tools::HookSourceRequest& Request,
                             const Tools::HookModuleRequest& Module, const std::string& SourceName, bool bValidateOnly)
{
	const auto Source = fs::canonical(Path::PathFromUtf8(SourceName));
	const SourceRequest Options{Request.CompilationDatabase, Request.ResourceDirectory, Source,
	                            Request.AnalysisArguments};
	std::string Bytes = File::ReadFile(Source);
	const auto Command = CompilationDatabase::LoadCompileCommand(Compiler, Options);
	const auto Unit = TranslationUnitParser::ParseUnit(Compiler, Command, Source);
	HookUnitAnalysis Result{Source, {}, {}, {}, std::nullopt};
	if (Request.bStockSourceCopies || (bValidateOnly && Module.Root))
	{
		if (!Module.Root)
		{
			throw std::runtime_error("Automatic Hook source copies require a module root.");
		}
		CollectHookDefinitions(Compiler, Unit.Get(), *Module.Root, Module.Dispatchers, Result, bValidateOnly);
		return Result;
	}

	SourceEdits Work{Compiler,
	                 Compiler.clang_getFile(Unit.Get(), SourceName.c_str()),
	                 Source,
	                 Bytes,
	                 Module.Dispatchers,
	                 Result.Found,
	                 {},
	                 bValidateOnly};
	Work.Visit(Compiler.clang_getTranslationUnitCursor(Unit.Get()));
	if (Result.Found.empty())
	{
		return Result;
	}
	if (Bytes != File::ReadFile(Source))
	{
		throw std::runtime_error("Hook source changed during analysis: " + SourceName);
	}
	Result.Rewritten = Tools::HookSourceResult{Module.Owner, SourceName, std::move(Bytes), std::nullopt, std::nullopt};
	if (!bValidateOnly)
	{
		auto Code = RewriteBytes(Result.Rewritten->Original, Work.Edits);
		const std::size_t Start = Code.starts_with("\xef\xbb\xbf") ? 3 : 0;
		Code.insert(Start,
		            "#include \"" + Module.Owner + ".modextensions.h\"\n#line 1 " + Json(SourceName).dump() + "\n");
		Result.Rewritten->Code = std::move(Code);
	}
	return Result;
}

std::vector<Tools::HookSourceResult> MergeModule(const Tools::HookModuleRequest& Module,
                                                 std::vector<Tools::ArtifactRef<HookUnitAnalysis>>& Units,
                                                 bool bScanHeaderDefinitions, bool bValidateOnly,
                                                 const HookSourceWriter::HeaderInsertions& Headers)
{
	std::set<fs::path> TranslationUnits;
	std::set<std::string> Found;
	std::map<std::string, std::pair<fs::path, unsigned>> Definitions;
	std::map<fs::path, SourceCopy> Copies;
	std::vector<Tools::HookSourceResult> Output;
	for (auto& Artifact : Units)
	{
		auto Unit = Artifact.Take();
		TranslationUnits.insert(Unit.Unit);
		for (const auto& Usr : Unit.Found)
		{
			if (!Found.insert(Usr).second)
			{
				throw std::runtime_error("Automatic Hook has multiple C++ definitions: " + Usr);
			}
		}
		if (Unit.Rewritten)
		{
			if (Unit.Rewritten->Original != File::ReadFile(Unit.Unit))
			{
				throw std::runtime_error("Hook source changed during analysis: " + Unit.Rewritten->Source);
			}
			Output.push_back(std::move(*Unit.Rewritten));
		}
		for (auto& Definition : Unit.Definitions)
		{
			const auto Position = std::pair{Definition.Source, Definition.Offset};
			const auto [Existing, Inserted] = Definitions.emplace(Definition.Usr, Position);
			if (!Inserted)
			{
				if (Existing->second != Position)
				{
					throw std::runtime_error("Automatic Hook " + Module.Dispatchers.at(Definition.Usr) +
					                         " has multiple C++ definitions: " + Path::PathToUtf8(Definition.Source));
				}
				continue;
			}
			const auto& Original = Unit.Originals.at(Definition.Source);
			auto [Copy, bNewCopy] = Copies.try_emplace(Definition.Source);
			if (bNewCopy)
			{
				Copy->second.Original = Original;
			}
			else if (Copy->second.Original != Original)
			{
				throw std::runtime_error("Hook source changed during analysis: " + Path::PathToUtf8(Definition.Source));
			}
			auto& Edits = Copy->second.Edits;
			Edits.insert(Edits.end(), std::make_move_iterator(Definition.Edits.begin()),
			             std::make_move_iterator(Definition.Edits.end()));
		}
	}
	for (const auto& [Usr, Dispatcher] : Module.Dispatchers)
	{
		if (!Found.contains(Usr) && !Definitions.contains(Usr))
		{
			throw std::runtime_error(std::string(bScanHeaderDefinitions ? "Missing definition for "
			                                                            : "Missing out-of-line definition for ") +
			                         Dispatcher + " in " + Module.Owner + " analysis translation units.");
		}
	}
	// Merge host accessors in original byte coordinates. A header can contain both an
	// inline Hook and multiple marked classes, and must have just one source-map entry.
	if (const auto Owner = Headers.find(Module.Owner); !bValidateOnly && Owner != Headers.end())
	{
		for (const auto& [Source, Insertions] : Owner->second)
		{
			auto [It, bNew] = Copies.try_emplace(Source);
			auto& Copy = It->second;
			if (bNew)
			{
				Copy.Original = File::ReadFile(Source);
			}
			for (const auto& Insertion : Insertions)
			{
				const auto Anchor = Insertion.Offset;
				const auto At = Anchor + (Insertion.bAfter ? 1 : 0);
				if (Anchor >= Copy.Original.size() || Copy.Original[Anchor] != Insertion.Anchor ||
				    std::ranges::any_of(Copy.Edits, [At](const Edit& Existing)
				                        { return Existing.Begin == At || (Existing.Begin < At && At < Existing.End); }))
				{
					throw std::runtime_error(Insertion.Origin + ": cannot place private accessor in " +
					                         Path::PathToUtf8(Source));
				}
				Copy.Edits.push_back({At, At, Insertion.Text});
			}
		}
	}
	for (auto& [Source, Copy] : Copies)
	{
		if (Copy.Original != File::ReadFile(Source))
		{
			throw std::runtime_error("Hook source changed during analysis: " + Path::PathToUtf8(Source));
		}
		Tools::HookSourceResult Record{Module.Owner, Path::PathToUtf8(Source), std::move(Copy.Original), std::nullopt,
		                               !TranslationUnits.contains(Source)};
		if (!bValidateOnly)
		{
			Record.Code = RewriteBytes(Record.Original, Copy.Edits);
		}
		Output.push_back(std::move(Record));
	}
	return Output;
}
} // namespace

std::vector<Tools::HookSourceResult> HookSourceWriter::Analyze(const Tools::HookSourceRequest& Request,
                                                               bool bValidateOnly, const HeaderInsertions& Headers)
{
	const Clang Compiler(Request.ClangLibrary);
	std::size_t Total = 0;
	for (const auto& Module : Request.Modules)
	{
		Total += Module.Sources.size();
	}
	Tools::BuildProgress Progress("ModTool source", Total);
	Tools::WorkflowPlan Plan;
	std::vector<Tools::ArtifactRef<std::vector<Tools::HookSourceResult>>> Modules;
	for (const auto& Module : Request.Modules)
	{
		std::vector<Tools::ArtifactRef<HookUnitAnalysis>> Units;
		std::vector<Tools::TaskId> Inputs;
		for (const std::string& Source : Module.Sources)
		{
			auto Unit = Plan.Add(
			    [&, Owner = &Module, SourceName = &Source]
			    {
				    Progress.Advance(std::string(bValidateOnly ? "Validate Hooks in " : "Analyze Hooks in ") +
				                     Owner->Owner + "/" + Path::PathToUtf8(Path::PathFromUtf8(*SourceName).filename()));
				    // LIFETIME: Analyze borrows the request and loaded Clang API
				    // throughout the synchronous plan run below.
				    return AnalyzeUnit(Compiler, Request, *Owner, *SourceName, bValidateOnly);
			    },
			    {}, Tools::TaskResource::TranslationUnit);
			Inputs.push_back(Unit.Producer());
			Units.push_back(std::move(Unit));
		}
		// Merge the complete module before rewriting shared headers. Multiple
		// translation units can see the same Hook definition.
		const bool bScanHeaderDefinitions = Request.bStockSourceCopies || (bValidateOnly && Module.Root);
		Modules.push_back(
		    Plan.Add([Owner = &Module, Units = std::move(Units), bScanHeaderDefinitions, bValidateOnly, &Headers]() mutable
		             { return MergeModule(*Owner, Units, bScanHeaderDefinitions, bValidateOnly, Headers); },
		             std::move(Inputs)));
	}
	Plan.Run();
	std::vector<Tools::HookSourceResult> Output;
	for (auto& Module : Modules)
	{
		auto Records = Module.Take();
		Output.insert(Output.end(), std::make_move_iterator(Records.begin()), std::make_move_iterator(Records.end()));
	}
	return Output;
}

void HookSourceWriter::Rewrite(const fs::path& RequestFile, bool bValidateOnly)
{
	const auto Input = Tools::HookProtocol::ReadRequest(Json::parse(File::ReadFile(RequestFile)));
	std::cout << Tools::HookProtocol::WriteResults(Analyze(Input, bValidateOnly)).dump() << '\n';
}
} // namespace Mod::SourceTool
