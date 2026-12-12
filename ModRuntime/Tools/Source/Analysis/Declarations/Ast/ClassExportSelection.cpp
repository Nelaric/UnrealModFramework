// Copyright (c) 2026 Nelaric Contributors
/** @file ClassExportSelection.cpp
 * @brief Binds direct methods of marked records without retaining translation-unit cursors.
 */
#include "ClassExportSelection.h"

#include "Analysis/ClangTranslationUnit.h"
#include "Analysis/Declarations/Ast/CursorSource.h"
#include "Analysis/Declarations/Ast/DeclarationBinding.h"
#include "Analysis/Declarations/Ast/FullViewSelection.h"
#include "Analysis/Declarations/Ast/TypeResolution.h"
#include "Analysis/Declarations/Files/DiagnosticLocation.h"
#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Metadata/MetadataValidator.h"
#include "Analysis/Declarations/Scan/Lexer.h"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>

namespace Mod::HeaderTool
{
namespace
{
std::string Identity(ClangLibrary& Clang, CXCursor Cursor)
{
	return Clang.String(Clang.clang_getCursorUSR(Clang.clang_getCanonicalCursor(Cursor)));
}

bool HasFlag(const ExportMacro& Marker, const std::string& Name)
{
	return std::ranges::find(Marker.Fields, Name, &MetadataField::Name) != Marker.Fields.end();
}

std::string Location(const ExportMacro& Marker)
{
	return DiagnosticLocation::FormatDiagnosticLocation(Marker.File, Marker.Line, Marker.Column);
}

// Visit only this declaration's immediate children. In particular, never follow base specifiers.
std::vector<CXCursor> DirectMethods(ClangLibrary& Clang, CXCursor Record)
{
	struct MethodList
	{
		std::vector<CXCursor> Methods;
		std::exception_ptr Error;
	} List;
	Clang.clang_visitChildren(
	    Record,
	    [](CXCursor Child, CXCursor, CXClientData Data)
	    {
		    auto& Result = *static_cast<MethodList*>(Data);
		    if (Child.kind == CXCursor_CXXMethod)
		    {
			    try
			    {
				    Result.Methods.push_back(Child);
			    }
			    catch (...)
			    {
				    Result.Error = std::current_exception();
				    return CXChildVisit_Break;
			    }
		    }
		    return CXChildVisit_Continue;
	    },
	    &List);
	if (List.Error)
	{
		std::rethrow_exception(List.Error);
	}
	return std::move(List.Methods);
}

PrivateMemberAccess AccessSites(ClangLibrary& Clang, CXCursor Record, const Source& File, const ExportMacro& Method,
                                const GenerationModel& Model)
{
	if (!Model.Input.bStockSourceCopies && !Model.bSDKContract)
	{
		CursorSource::Fail(Method, "private API requires a host build that substitutes generated header copies.");
	}
	const auto End = CursorSource::ReadExpansionPosition(
	    Clang, Clang.clang_getRangeEnd(Clang.clang_getCursorExtent(Record)));
	if (End.Offset == 0 || End.Offset > File.Text.size() || File.Text[End.Offset - 1] != '}' ||
	    CursorSource::Key(End.File) != CursorSource::Key(File.Path))
	{
		CursorSource::Fail(Method, "cannot insert the private accessor at the end of the class definition.");
	}
	const auto Terminator = Detail::Lexer(File.Path, File.Text, End.Offset, false).Read();
	if (Terminator.Punctuation != ';')
	{
		CursorSource::Fail(Method, "a private accessor requires a standalone class definition ending in ';'.");
	}
	return {End.Offset - 1, Terminator.End};
}
} // namespace

void ClassExportSelection::Mark(ClangLibrary& Clang, const Source& File, const std::vector<CXCursor>& Records,
                                ExportMacro Marker)
{
	CXCursor Candidate{};
	std::size_t Nearest = File.Text.size() + 1;
	for (const auto Record : Records)
	{
		const auto Start = CursorSource::ReadExpansionPosition(
		    Clang, Clang.clang_getRangeStart(Clang.clang_getCursorExtent(Record)));
		if (Start.Offset >= Marker.Offset + Marker.Length && Start.Offset < Nearest && !Start.File.empty() &&
		    CursorSource::Key(Start.File) == CursorSource::Key(File.Path))
		{
			Candidate = Record;
			Nearest = Start.Offset;
		}
	}
	if (Candidate.kind != CXCursor_ClassDecl && Candidate.kind != CXCursor_StructDecl)
	{
		CursorSource::Fail(Marker, "expected a class declaration or definition after the marker.");
	}
	DeclarationBinding::CheckGap(Marker, File, Nearest);
	const auto Usr = Identity(Clang, Candidate);
	if (Usr.empty() || Clang.String(Clang.clang_getCursorSpelling(Candidate)).empty())
	{
		CursorSource::Fail(Marker, "a named class with a stable C++ declaration identity is required.");
	}
	const bool bPublic = HasFlag(Marker, "ExportPublic");
	const bool bPrivate = HasFlag(Marker, "ExportPrivate");
	const auto Found = Selections.find(Usr);
	if (Found != Selections.end())
	{
		const auto& Previous = Found->second;
		if (Previous.bPublic != bPublic || Previous.bPrivate != bPrivate)
		{
			CursorSource::Fail(Marker, "conflicting selection for '" + Previous.Name + "' first marked at " +
			                               Location(Previous.Marker) + ".");
		}
		return;
	}
	std::string Name;
	try
	{
		Name = CursorSource::QualifiedName(Clang, Candidate);
	}
	catch (const std::exception& Error)
	{
		CursorSource::Fail(Marker, Error.what());
	}
	Selections.emplace(Usr, Selection{std::move(Marker), std::move(Name), bPublic, bPrivate});
}

bool ClassExportSelection::Reserve(ClangLibrary& Clang, const Source& File, CXCursor Method,
                                   const ExportMacro& Marker)
{
	const auto Usr = Identity(Clang, Method);
	if (Usr.empty())
	{
		CursorSource::Fail(Marker, "cannot resolve the canonical method declaration.");
	}
	const bool bAPI = Marker.Name == "MOD_EXPORT_API";
	if ((bAPI && Callbacks.contains(Usr)) || (!bAPI && ExplicitAPIs.contains(Usr)))
	{
		CursorSource::Fail(Marker, "a callback cannot also be exported as a callable API.");
	}
	if (!bAPI)
	{
		Callbacks.insert(Usr);
		return false;
	}
	ExplicitAPIs.insert(Usr);
	if (Clang.clang_getCXXAccessSpecifier(Method) != CX_CXXPrivate)
	{
		return false;
	}
	const auto Start = CursorSource::ReadExpansionPosition(
	    Clang, Clang.clang_getRangeStart(Clang.clang_getCursorExtent(Method)));
	const bool bReflected = DeclarationBinding::CheckGap(Marker, File, Start.Offset);
	const auto [It, bNew] = PrivateAPIs.try_emplace(
	    Usr, PrivateMarker{Marker, Clang.String(Clang.clang_getCursorSpelling(Method)), bReflected});
	if (!bNew && (It->second.Marker.Arguments != Marker.Arguments || It->second.bReflected != bReflected))
	{
		CursorSource::Fail(Marker, "conflicting method metadata with " + Location(It->second.Marker) + ".");
	}
	return true;
}

bool ClassExportSelection::IsCallback(const std::string& Usr) const
{
	return Callbacks.contains(Usr);
}

void ClassExportSelection::BindDefinitions(GenerationModel& Model, Traversal& Facts, const ModuleInput& Module,
                                           const fs::path& Unit, const std::vector<std::string>& Arguments,
                                           const MetadataOptions& Options, std::map<std::string, FullView>& FullViews)
{
	for (const auto& [Key, Records] : Facts.Records)
	{
		const auto& File = Facts.SourcePaths.at(Key);
		if (TypeResolution::OwnerModule(Model.Input, File) != &Module)
		{
			continue;
		}
		for (const auto Record : Records)
		{
			if (!Facts.Clang.clang_isCursorDefinition(Record))
			{
				continue;
			}
			const auto Usr = Identity(Facts.Clang, Record);
			if (Usr.empty())
			{
				continue;
			}
			unsigned Offset = 0;
			Facts.Clang.clang_getExpansionLocation(Facts.Clang.clang_getCursorLocation(Record), nullptr, nullptr,
			                                       nullptr, &Offset);
			const auto [It, bNew] = Definitions.try_emplace(Usr, Definition{Unit, File, Offset});
			auto& Site = It->second;
			if (!bNew && (Site.File != File || Site.Offset != Offset))
			{
				Site.bAmbiguous = true;
			}
			const auto SelectionIt = Selections.find(Usr);
			if (SelectionIt == Selections.end())
			{
				// A separate unit can still mark a forward declaration of this class.
				if (bNew)
				{
					Commands.try_emplace(Unit, Arguments);
				}
				continue;
			}
			auto& Policy = SelectionIt->second;
			if (!Policy.bExpanded && !Site.bAmbiguous)
			{
				Expand(Model, Facts.Clang, Facts.Tu, Record, Policy, Site, Options, FullViews);
			}
		}
	}
}

void ClassExportSelection::Finish(GenerationModel& Model, ClangLibrary& Clang, const MetadataOptions& Options,
                                  std::map<std::string, FullView>& FullViews)
{
	std::map<fs::path, std::vector<std::string>> Late;
	for (const auto& [Usr, Policy] : Selections)
	{
		const auto Found = Definitions.find(Usr);
		if (Found == Definitions.end())
		{
			CursorSource::Fail(Policy.Marker, "no complete definition of '" + Policy.Name + "' in an export module.");
		}
		if (Found->second.bAmbiguous)
		{
			CursorSource::Fail(Policy.Marker, "multiple definitions of '" + Policy.Name + "' in this target.");
		}
		if (!Policy.bExpanded)
		{
			Late[Found->second.Unit].push_back(Usr);
		}
	}
	// Reopen only units whose definitions preceded the first visible marker. Never retain a
	// CXCursor across the translation-unit capacity boundary or reinterpret a header in isolation.
	for (const auto& [Unit, Records] : Late)
	{
		Tools::ClangTranslationUnit Parsed(Clang.TranslationUnit, Commands.at(Unit),
		                                   CXTranslationUnit_DetailedPreprocessingRecord |
		                                       CXTranslationUnit_SkipFunctionBodies |
		                                       CXTranslationUnit_LimitSkipFunctionBodiesToPreamble);
		for (const auto& Usr : Records)
		{
			auto& Policy = Selections.at(Usr);
			const auto& Site = Definitions.at(Usr);
			const auto Tu = Parsed.Get();
			const auto File = Tu ? Clang.clang_getFile(Tu, Path::PathToUtf8(Site.File).c_str()) : nullptr;
			if (!File || Parsed.ErrorCode() != CXError_Success)
			{
				CursorSource::Fail(Policy.Marker, "cannot reopen the defining unit for '" + Policy.Name + "'.");
			}
			const auto Record = Clang.clang_getCursor(Tu, Clang.clang_getLocationForOffset(Tu, File, Site.Offset));
			if (!Clang.clang_isCursorDefinition(Record) || Identity(Clang, Record) != Usr)
			{
				CursorSource::Fail(Policy.Marker, "cannot resolve the recorded definition of '" + Policy.Name + "'.");
			}
			Expand(Model, Clang, Tu, Record, Policy, Site, Options, FullViews);
		}
	}
	for (const auto& [Usr, Explicit] : PrivateAPIs)
	{
		if (!Explicit.bBound)
		{
			CursorSource::Fail(Explicit.Marker, "private method '" + Explicit.Method +
			                                       "' requires MOD_EXPORT_CLASS(ExportPrivate) on its declaring class.");
		}
	}
}

void ClassExportSelection::Expand(GenerationModel& Model, ClangLibrary& Clang, CXTranslationUnit Tu, CXCursor Record,
                                  Selection& Policy, const Definition& Site, const MetadataOptions& Options,
                                  std::map<std::string, FullView>& FullViews)
{
	CXFile Header = nullptr;
	Clang.clang_getExpansionLocation(Clang.clang_getCursorLocation(Record), &Header, nullptr, nullptr, nullptr);
	const Source File(Clang, Tu, Header, Site.File);
	if (File.IsEditorOnly(Site.Offset))
	{
		CursorSource::Fail(Policy.Marker, "'" + Policy.Name + "' has an editor-only definition.");
	}
	const auto Methods = DirectMethods(Clang, Record);
	std::string ClassScope;
	if (const auto Published = std::ranges::find(Model.APIs, Policy.Name, &APIExport::Owner);
	    Published != Model.APIs.end())
	{
		ClassScope = Published->Scope;
	}
	// Private method markers are deferred until a class grant is known. Their explicit
	// scope applies to sibling methods regardless of their order in the source file.
	for (const auto Method : Methods)
	{
		const auto Explicit = PrivateAPIs.find(Identity(Clang, Method));
		if (Explicit == PrivateAPIs.end() || !Policy.bPrivate)
		{
			continue;
		}
		const auto& Fields = Explicit->second.Marker.Fields;
		if (const auto Scope = std::ranges::find(Fields, "Scope", &MetadataField::Name); Scope != Fields.end())
		{
			ClassScope = Scope->Value.Text;
			break;
		}
	}
	std::optional<PrivateMemberAccess> Access;
	std::set<std::string> Seen;
	for (const auto Method : Methods)
	{
		const auto Level = Clang.clang_getCXXAccessSpecifier(Method);
		if (!((Policy.bPublic && Level == CX_CXXPublic) || (Policy.bPrivate && Level == CX_CXXPrivate)) ||
		    Clang.clang_CXXMethod_isStatic(Method) || Clang.clang_CXXMethod_isDeleted(Method) ||
		    Clang.clang_CXXMethod_isDefaulted(Method))
		{
			continue;
		}
		const auto Name = Clang.String(Clang.clang_getCursorSpelling(Method));
		CXFile Origin = nullptr;
		unsigned Line = 0;
		unsigned Column = 0;
		unsigned Offset = 0;
		Clang.clang_getExpansionLocation(Clang.clang_getCursorLocation(Method), &Origin, &Line, &Column, &Offset);
		// GENERATED_BODY and the UHT thunks expand at a macro token, not at an authored method name.
		if (Name.empty() || Name.starts_with("operator") || Origin != Header || File.IsEditorOnly(Offset) ||
		    Offset >= File.Text.size() || File.Text.compare(Offset, Name.size(), Name) != 0)
		{
			continue;
		}
		const auto Usr = Identity(Clang, Method);
		const auto Explicit = PrivateAPIs.find(Usr);
		if (Callbacks.contains(Usr) || (ExplicitAPIs.contains(Usr) && Explicit == PrivateAPIs.end()) ||
		    !Seen.insert(Usr).second)
		{
			continue;
		}
		ExportMacro Marker;
		Marker.Name = "MOD_EXPORT_API";
		Marker.File = Site.File;
		Marker.Line = Line;
		Marker.Column = Column;
		Marker.Offset = Offset;
		Marker.ArgumentsOffset = Offset;
		Marker.Length = Name.size();
		const auto Qualified = Policy.Name + "::" + Name;
		try
		{
			if (Usr.empty())
			{
				CursorSource::Fail(Marker, "requires a concrete method with a stable identity.");
			}
			if (Explicit != PrivateAPIs.end())
			{
				Marker = Explicit->second.Marker;
			}
			else
			{
				// Resolve the same schema defaults as MOD_EXPORT_API(). Class flags are not API metadata.
				const auto Diagnostics = ValidateMetadata(Marker, &Options, File.Text);
				if (!Diagnostics.empty())
				{
					throw std::runtime_error(Diagnostics.front());
				}
			}
			if (Level == CX_CXXPrivate && !Access)
			{
				Access = AccessSites(Clang, Record, File, Marker, Model);
			}
			auto API = DeclarationBinding::BindMethod(Model, Clang, Marker, Method,
			                                          Explicit != PrivateAPIs.end() && Explicit->second.bReflected,
			                                          Level == CX_CXXPrivate ? Access : std::nullopt, ClassScope);
			API.bClassMember = Explicit == PrivateAPIs.end();
			const auto& Scopes = Options.Choices.at("APIScopes");
			if (std::ranges::find(Scopes, API.Scope) == Scopes.end())
			{
				CursorSource::Fail(Marker, "Scope '" + API.Scope + "' is not enabled in APIScopes.");
			}
			if (Explicit != PrivateAPIs.end())
			{
				FullViewSelection::SelectFullViews(Model, Clang, Method, API, FullViews);
				Explicit->second.bBound = true;
			}
			Model.APIs.push_back(std::move(API));
		}
		catch (const std::exception& Error)
		{
			const std::string Message = Error.what();
			if (Message.find("): error:") != std::string::npos)
			{
				throw std::runtime_error(Message + " Selected method: " + Qualified + ".");
			}
			CursorSource::Fail(Marker, Qualified + ": " + Message);
		}
	}
	Policy.bExpanded = true;
}
} // namespace Mod::HeaderTool
