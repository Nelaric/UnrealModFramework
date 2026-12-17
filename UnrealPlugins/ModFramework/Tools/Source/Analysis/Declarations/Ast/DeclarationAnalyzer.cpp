// Copyright (c) 2026 Nelaric Contributors
#include "DeclarationAnalyzer.h"
#include "Analysis/ClangTranslationUnit.h"
#include "Analysis/Declarations/Ast/ExtensionBinding.h"

#include "Common/Process/BuildProgress.h"
#include "Execution/WorkflowPlan.h"
#include "Analysis/Declarations/Ast/AnalysisArguments.h"
#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/ClassExportSelection.h"
#include "Analysis/Declarations/Ast/CursorSource.h"
#include "Analysis/Declarations/Ast/DeclarationBinding.h"
#include "Analysis/Declarations/Ast/FullView.h"
#include "Analysis/Declarations/Ast/FullViewSelection.h"
#include "Analysis/Declarations/Ast/Source.h"
#include "Analysis/Declarations/Ast/Traversal.h"
#include "Analysis/Declarations/Ast/TypeResolution.h"
#include "Analysis/Declarations/Files/DiagnosticLocation.h"
#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/ExportNames.h"
#include "Analysis/Declarations/Generation/ModuleInput.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"
#include "Analysis/Declarations/Generation/TypeIdentity.h"
#include "Analysis/Declarations/Metadata/MetadataOptions.h"
#include "Analysis/Declarations/Metadata/MetadataOptionsReader.h"
#include "Analysis/Declarations/Metadata/MetadataParser.h"
#include "Analysis/Declarations/Metadata/MetadataValidator.h"
#include "Analysis/Declarations/Project/Project.h"
#include "Analysis/Declarations/Project/ProjectSources.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"
#include "Host/Files/Path.h"
#include "Host/Files/File.h"

#include "ModExportMetadataSchema.h"

#include <algorithm>
#include <cctype>
#include <clang-c/Index.h>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Returns a lowercase file extension for host-independent comparisons.
std::string LowerExtension(const fs::path& File)
{
	auto Extension = Path::PathToUtf8(File.extension());
	std::ranges::transform(Extension, Extension.begin(),
	                       [](unsigned char Character) { return static_cast<char>(std::tolower(Character)); });
	return Extension;
}

/// Appends the quoted include names found in a source text.
void CollectIncludes(std::string_view Text, std::vector<std::string>& Out)
{
	constexpr std::string_view Directive = "#include";
	constexpr char Quote = '"';
	for (auto At = Text.find(Directive); At != std::string_view::npos; At = Text.find(Directive, At + 1))
	{
		const auto Open = Text.find(Quote, At);
		if (Open == std::string_view::npos)
		{
			break;
		}
		const auto Close = Text.find(Quote, Open + 1);
		if (Close == std::string_view::npos)
		{
			break;
		}
		Out.emplace_back(Text.substr(Open + 1, Close - Open - 1));
	}
}

/// Resolves a quoted include against the including directory and the known roots.
std::optional<fs::path> ResolveInclude(const fs::path& From, const std::string& Name,
                                       const std::vector<fs::path>& Roots)
{
	std::vector<fs::path> Candidates{From.parent_path() / Name};
	for (const auto& Root : Roots)
	{
		Candidates.push_back(Root / Name);
	}
	for (const auto& Candidate : Candidates)
	{
		std::error_code Error;
		if (fs::is_regular_file(Candidate, Error))
		{
			return fs::weakly_canonical(Candidate);
		}
	}
	return std::nullopt;
}

/// Selects the translation units whose include closure reaches an export marker.
std::set<fs::path> UnitsReachingExports(const GenerationInput& Input)
{
	std::vector<fs::path> Roots;
	for (const auto& [Name, Root] : Input.PathRoots)
	{
		for (const auto& Directory : {Root, Root / "Public", Root / "Private", Root / "Classes"})
		{
			Roots.push_back(Directory);
		}
	}
	std::map<fs::path, std::vector<fs::path>> Edges;
	std::set<fs::path> Marked;
	for (const auto& Module : Input.Modules)
	{
		std::error_code Error;
		if (!fs::is_directory(Module.Root, Error))
		{
			continue;
		}
		for (auto It = fs::recursive_directory_iterator(Module.Root); It != fs::recursive_directory_iterator(); ++It)
		{
			if (!It->is_regular_file())
			{
				continue;
			}
			const auto Extension = LowerExtension(It->path());
			if (Extension != ".h" && Extension != ".hpp" && Extension != ".inl" && Extension != ".cpp")
			{
				continue;
			}
			const auto File = fs::weakly_canonical(It->path());
			std::string Text;
			try
			{
				Text = Mod::BuildTool::File::ReadFile(File);
			}
			catch (const std::exception&)
			{
				// Unreadable inputs must not be skipped silently.
				Marked.insert(File);
				continue;
			}
			if (Text.find("MOD_EXPORT_") != std::string::npos)
			{
				Marked.insert(File);
			}
			auto& Targets = Edges[File];
			std::vector<std::string> Names;
			CollectIncludes(Text, Names);
			for (const auto& Name : Names)
			{
				if (const auto Resolved = ResolveInclude(File, Name, Roots))
				{
					Targets.push_back(*Resolved);
				}
			}
		}
	}
	std::map<fs::path, std::vector<fs::path>> Includers;
	for (const auto& [From, Targets] : Edges)
	{
		for (const auto& Target : Targets)
		{
			Includers[Target].push_back(From);
		}
	}
	std::set<fs::path> Reached = Marked;
	std::vector<fs::path> Pending(Marked.begin(), Marked.end());
	while (!Pending.empty())
	{
		const auto Current = Pending.back();
		Pending.pop_back();
		for (const auto& Includer : Includers[Current])
		{
			if (Reached.insert(Includer).second)
			{
				Pending.push_back(Includer);
			}
		}
	}
	std::set<fs::path> Needed;
	for (const auto& Module : Input.Modules)
	{
		for (const auto& Unit : Module.TranslationUnits)
		{
			if (Reached.contains(fs::weakly_canonical(Unit)))
			{
				Needed.insert(Unit);
			}
		}
	}
	return Needed;
}

std::size_t DeclarationAnalyzer::PlannedSteps(const GenerationInput& Input)
{
	std::size_t Steps = 6; // Five preparation steps and final export validation.
	for (const auto& Module : Input.Modules)
	{
		Steps += 6 * Module.TranslationUnits.size();
	}
	return Steps;
}

GenerationModel DeclarationAnalyzer::Analyze(GenerationInput Input, const fs::path& OptionsFile,
                                             const fs::path& ClangPath, const fs::path& AnalysisDatabase,
                                             bool bSDKContract, Tools::BuildProgress& Progress)
{
	Progress.Advance("Read project metadata for " + Input.Target);
	GenerationModel Model;
	Model.Input = std::move(Input);
	Model.bSDKContract = bSDKContract;
	Model.Dependencies = {Model.Input.File, Model.Input.Database, Model.Input.Project.File};
	Model.Dependencies.insert(AnalysisDatabase);
	const auto TargetDirectory = Model.Input.Project.Root / "Source";
	if (fs::is_directory(TargetDirectory))
	{
		for (const auto& Entry : fs::directory_iterator(TargetDirectory))
		{
			if (Entry.is_regular_file() && Path::PathToUtf8(Entry.path().filename()).ends_with(".Target.cs"))
			{
				Model.Dependencies.insert(Entry.path());
			}
		}
	}
	for (const auto& Module : Model.Input.Modules)
	{
		const auto Rules = Module.Root / (Module.Name + ".Build.cs");
		if (fs::exists(Rules))
		{
			Model.Dependencies.insert(Rules);
		}
	}
	const auto Options = MetadataOptionsReader::LoadMetadataOptions(
	    Model.Input.Project,
	    OptionsFile.empty() ? Model.Input.Project.Root / Mod::ExportMetadata::Schema::SnapshotPath : OptionsFile);
	Model.Dependencies.insert(Options.File);
	Model.Dependencies.insert(Options.Inputs.begin(), Options.Inputs.end());
	Model.ConfigRoots = Options.ConfigRoots;
	std::map<std::string, fs::path> SourcePaths;
	Project Modules = Model.Input.Project;
	for (const auto& Module : Model.Input.Modules)
	{
		Modules.Directories.push_back(Module.Root);
	}
	Progress.Advance("Discover C++ source files for " + Model.Input.Target);
	for (const auto& File : ProjectSources::CollectSourceFiles(Modules))
	{
		Model.Dependencies.insert(File);
		const auto* Owner = TypeResolution::OwnerModule(Model.Input, File);
		if (!Owner || !Owner->bCppExports)
		{
			continue;
		}
		SourcePaths.emplace(CursorSource::Key(File), File);
	}
	Progress.Advance("Indexed " + std::to_string(SourcePaths.size()) + " C++ files in export modules");
	Progress.Advance("Read the UBT compilation database for " + Model.Input.Target);
	ClangLibrary Clang(ClangPath);
	Model.ClangVersion = Clang.String(Clang.clang_getClangVersion());
	const auto Database = nlohmann::json::parse(TextFile::ReadTextFile(AnalysisDatabase));
	if (!Database.is_array())
	{
		throw std::runtime_error("Expected an actual UBT compilation database array.");
	}
	Progress.Advance("Index " + std::to_string(Database.size()) + " UBT compile commands for " + Model.Input.Target);
	std::multimap<std::string, const nlohmann::json*> Entries;
	for (const auto& Entry : Database)
	{
		const auto Directory = Path::PathFromUtf8(Entry.at("directory").get<std::string>());
		Entries.emplace(CursorSource::Key(Directory / Path::PathFromUtf8(Entry.at("file").get<std::string>())), &Entry);
	}
	struct PreparedUnit
	{
		const ModuleInput* Module;
		fs::path Unit;
		fs::path Directory;
		std::string Name;
		PreparedAnalysisCommand Command;
	};
	struct AnalyzedUnit
	{
		Tools::ClangTranslationUnit Unit;
		std::set<fs::path> Includes;
		Traversal Facts;
	};
	const auto& Inputs = std::as_const(Model.Input);
	const auto Prepare = [&](const ModuleInput& Module, const fs::path& Unit)
	{
		auto Name = Module.Name + "/" + Path::PathToUtf8(Unit.lexically_relative(Module.Root));
		Progress.Advance("Prepare the UBT compile command for " + Name);
		const auto [First, Last] = Entries.equal_range(CursorSource::Key(Unit));
		if (First == Last || std::next(First) != Last)
		{
			throw std::runtime_error("Require exactly one actual Target compilation command for " +
			                         DiagnosticLocation::QuoteDiagnosticPath(Unit));
		}
		const auto& Command = *First->second;
		const auto Arguments = Command.contains("arguments")
		                           ? Command.at("arguments").get<std::vector<std::string>>()
		                           : AnalysisArguments::SplitArguments(Command.at("command").get<std::string>());
		const auto Directory = Path::PathFromUtf8(Command.at("directory").get<std::string>());
		return PreparedUnit{&Module, Unit, Directory, std::move(Name),
		                    AnalysisArguments::AnalysisCommand(Arguments, Directory, Unit, Inputs)};
	};
	const auto Analyze = [&](const PreparedUnit& Prepared) -> AnalyzedUnit
	{
		const auto& Module = *Prepared.Module;
		const auto& Unit = Prepared.Unit;
		const auto& Name = Prepared.Name;
		Progress.Advance("Parse " + Name + " with libclang");
		Tools::ClangTranslationUnit TranslationUnit(Clang.TranslationUnit, Prepared.Command.Arguments,
		                                            CXTranslationUnit_DetailedPreprocessingRecord |
		                                                CXTranslationUnit_SkipFunctionBodies |
		                                                CXTranslationUnit_LimitSkipFunctionBodiesToPreamble);
		const auto Tu = TranslationUnit.Get();
		if (TranslationUnit.ErrorCode() != CXError_Success || !Tu)
		{
			throw std::runtime_error("libclang could not parse " + DiagnosticLocation::QuoteDiagnosticPath(Unit) +
			                         "; check the locked analysis arguments.");
		}
		const auto DiagnosticCount = Clang.clang_getNumDiagnostics(Tu);
		Progress.Advance("Parsed " + Name + " with " + std::to_string(DiagnosticCount) + " compiler diagnostics");
		std::string Errors;
		for (unsigned I = 0; I < DiagnosticCount; ++I)
		{
			const auto Diagnostic = Clang.clang_getDiagnostic(Tu, I);
			if (Clang.clang_getDiagnosticSeverity(Diagnostic) >= CXDiagnostic_Error)
			{
				Errors += Clang.FormatDiagnostic(Diagnostic) + '\n';
			}
			Clang.clang_disposeDiagnostic(Diagnostic);
		}
		if (!Errors.empty())
		{
			throw std::runtime_error(Errors);
		}
		Progress.Advance("Collect include dependencies for " + Name);
		struct InclusionContext
		{
			ClangLibrary* Clang;
			std::set<fs::path>& Includes;
			fs::path Directory;
			Tools::BuildProgress& Progress;
			const std::string& UnitName;
			std::size_t Count = 0;
			std::exception_ptr Error;
		};
		std::set<fs::path> Includes;
		InclusionContext Inclusion{&Clang, Includes, Prepared.Directory, Progress, Name, 0, {}};
		Clang.clang_getInclusions(
		    Tu,
		    [](CXFile File, CXSourceLocation*, unsigned, CXClientData Data)
		    {
			    auto& Context = *static_cast<InclusionContext*>(Data);
			    if (Context.Error)
			    {
				    return;
			    }
			    try
			    {
				    const auto Name = Context.Clang->String(Context.Clang->clang_getFileName(File));
				    if (!Name.empty())
				    {
					    const auto Path = Path::PathFromUtf8(Name);
					    Context.Includes.insert(
					        fs::weakly_canonical(Path.is_absolute() ? Path : Context.Directory / Path));
					    if (++Context.Count % 512 == 0)
					    {
						    Context.Progress.AdvanceAdditional("Collected " + std::to_string(Context.Count) +
						                                       " include dependency records for " + Context.UnitName);
					    }
				    }
			    }
			    catch (...)
			    {
				    Context.Error = std::current_exception();
			    }
		    },
		    &Inclusion);
		if (Inclusion.Error)
		{
			std::rethrow_exception(Inclusion.Error);
		}
		Progress.Advance("Scan declarations and export markers in " + Name);
		Traversal Traversal{Clang, Tu, SourcePaths, Progress, Name, {}, {}, {}, {}, {}};
		Clang.clang_visitChildren(Clang.clang_getTranslationUnitCursor(Tu), Traversal::Visit, &Traversal);
		if (Traversal.Error)
		{
			std::rethrow_exception(Traversal.Error);
		}
		Progress.Advance("Validate the compiler target and module macros for " + Name);
		std::string Configuration = Inputs.Configuration == "DebugGame" ? "Development" : Inputs.Configuration;
		std::transform(Configuration.begin(), Configuration.end(), Configuration.begin(),
		               [](unsigned char C) { return std::toupper(C); });
		const auto Variant = Traversal.Macros.find("UMF_MHT_TARGET_CONFIGURATION");
		const bool bVariantMatches = Variant != Traversal.Macros.end() ? Variant->second == Inputs.Configuration
		                                                               : Inputs.Configuration != "DebugGame";
		const auto Info = Clang.clang_getTranslationUnitTargetInfo(Tu);
		if (!Info)
		{
			throw std::runtime_error("libclang did not report a compilation target for " + Unit.string());
		}
		const auto Triple = Clang.String(Clang.clang_TargetInfo_getTriple(Info));
		Clang.clang_TargetInfo_dispose(Info);
		const auto Cpu = Triple.substr(0, Triple.find('-'));
		const auto& Arch = Inputs.Architecture;
		const bool bSimulator = Arch.ends_with("simulator");
		const auto ExpectedCpu = Arch == "x64" ? "x86_64" : Arch == "arm64" || bSimulator ? "aarch64" : Arch;
		if ((Cpu == "arm64" ? "aarch64" : Cpu) != ExpectedCpu ||
		    (Triple.find("-apple-") != std::string::npos && Triple.ends_with("-simulator") != bSimulator))
		{
			throw std::runtime_error("Target architecture " + Arch + " does not match compiler triple " + Triple);
		}
		if (Traversal.Macros["UE_TARGET_NAME"] != Inputs.Target ||
		    Traversal.Macros["UE_MODULE_NAME"] != "\"" + Module.Name + "\"" ||
		    Traversal.Macros["UBT_COMPILED_PLATFORM"] != Inputs.Platform ||
		    Traversal.Macros["UE_BUILD_" + Configuration] != "1" || !bVariantMatches)
		{
			throw std::runtime_error(
			    "Compilation database does not match the declared UBT Target/module/configuration/platform: " +
			    DiagnosticLocation::QuoteDiagnosticPath(Unit));
		}
		return AnalyzedUnit{std::move(TranslationUnit), std::move(Includes), std::move(Traversal)};
	};
	std::map<std::pair<std::string, std::size_t>, std::size_t> Bound;
	std::map<std::string, std::size_t> ExplicitByUsr;
	ClassExportSelection Classes;
	std::map<std::string, FullView> FullViews;
	const auto Bind = [&](const PreparedUnit& Prepared, AnalyzedUnit Analyzed)
	{
		const auto& Module = *Prepared.Module;
		const auto& Unit = Prepared.Unit;
		const auto& Name = Prepared.Name;
		const auto Tu = Analyzed.Unit.Get();
		auto& Traversal = Analyzed.Facts;
		Model.Dependencies.insert(Unit);
		Model.Dependencies.insert(Prepared.Command.Dependencies.begin(), Prepared.Command.Dependencies.end());
		Model.Dependencies.merge(Analyzed.Includes);
		Model.Commands.push_back(Prepared.Command.Fingerprint);
		if (const auto It = Model.ContextMacros.find(Module.Name);
		    It != Model.ContextMacros.end() && It->second != Traversal.Macros)
		{
			throw std::runtime_error("Inconsistent Target macro context in module " + Module.Name);
		}
		Model.ContextMacros[Module.Name] = std::move(Traversal.Macros);

		if (const auto Methods = Traversal.Methods.find(CursorSource::Key(Unit)); Methods != Traversal.Methods.end())
		{
			for (const auto Method : Methods->second)
			{
				Model.NativeMethodUnits[Clang.String(Clang.clang_getCursorUSR(Method))].insert(Unit);
			}
		}
		if (Model.AllowsHeaderHookDefinitions())
		{
			for (const auto& [File, Methods] : Traversal.Methods)
			{
				if (File == CursorSource::Key(Unit) ||
				    TypeResolution::OwnerModule(Model.Input, SourcePaths.at(File)) != &Module)
				{
					continue;
				}
				for (const auto Method : Methods)
				{
					Model.HeaderMethodUnits[Clang.String(Clang.clang_getCursorUSR(Method))].insert(Unit);
				}
			}
		}
		for (const auto& [SourceKey, Expansions] : Traversal.ExportExpansions)
		{
			const auto& ExportFile = SourcePaths.at(SourceKey);
			if (TypeResolution::OwnerModule(Model.Input, ExportFile) != &Module)
			{
				continue;
			}
			Progress.AdvanceAdditional("Bind " + std::to_string(Expansions.size()) + " export markers in " +
			                           Module.Name + "/" +
			                           Path::PathToUtf8(ExportFile.lexically_relative(Module.Root)) + " from " + Name);
			CXFile File = nullptr;
			Clang.clang_getExpansionLocation(Clang.clang_getCursorLocation(Expansions.front()), &File, nullptr, nullptr,
			                                 nullptr);
			const Source Source(Clang, Tu, File, ExportFile);
			const auto& Methods = Traversal.Methods[SourceKey];
			for (const auto Expansion : Expansions)
			{
				auto Invocation = Source.ReadMacro(Clang, Expansion);
				if (!Invocation)
				{
					continue;
				}
				auto& Macro = *Invocation;
				Macro.Fields = ParseMetadata(Macro, Source.Text);
				const auto Diagnostics = ValidateMetadata(Macro, &Options, Source.Text);
				if (!Diagnostics.empty())
				{
					std::string Message;
					for (const auto& Diagnostic : Diagnostics)
					{
						Message += Diagnostic + '\n';
					}
					throw std::runtime_error(Message);
				}
				if (Macro.Name == "MOD_EXPORT_CLASS")
				{
					Classes.Mark(Clang, Source, Traversal.Records[SourceKey], std::move(Macro));
					continue;
				}
				CXCursor Candidate{};
				std::size_t Nearest = Source.Text.size() + 1;
				for (const auto Method : Methods)
				{
					const auto Start = CursorSource::ReadExpansionPosition(
					    Clang, Clang.clang_getRangeStart(Clang.clang_getCursorExtent(Method)));
					if (Start.Offset >= Macro.Offset + Macro.Length && Start.Offset < Nearest && !Start.File.empty() &&
					    CursorSource::Key(Start.File) == SourceKey)
					{
						Candidate = Method;
						Nearest = Start.Offset;
					}
				}
				if (Candidate.kind != CXCursor_CXXMethod)
				{
					CursorSource::Fail(Macro, "active marker has no supported member declaration.");
				}
				if (Classes.Reserve(Clang, Source, Candidate, Macro))
				{
					continue;
				}
				if (Macro.Name != "MOD_EXPORT_API")
				{
					BindExtension(Model, Clang, Source, std::move(Macro), Candidate);
					continue;
				}
				APIExport API;
				try
				{
					API = DeclarationBinding::Bind(Model, Clang, Macro, Source, Candidate);
					if (std::ranges::find(Options.Choices.at("APIScopes"), API.Scope) ==
					    Options.Choices.at("APIScopes").end())
					{
						CursorSource::Fail(Macro, "Scope '" + API.Scope + "' is not enabled in APIScopes.");
					}
					FullViewSelection::SelectFullViews(Model, Clang, Candidate, API, FullViews);
				}
				catch (const std::exception& Error)
				{
					if (std::string(Error.what()).find("): error:") != std::string::npos)
					{
						throw;
					}
					CursorSource::Fail(Macro, Error.what());
				}
				const auto KeyValue = std::make_pair(SourceKey, Macro.Offset);
				const auto [Declaration, bNew] = ExplicitByUsr.try_emplace(API.DeclarationUsr, Model.APIs.size());
				const auto [It, bNewSite] = Bound.try_emplace(KeyValue, Declaration->second);
				if (!bNewSite || !bNew)
				{
					auto& Previous = Model.APIs[It->second];
					if (Previous.DeclarationUsr != API.DeclarationUsr ||
					    Previous.SourceSignature != API.SourceSignature)
					{
						CursorSource::Fail(Macro, "inconsistent member declaration across translation units.");
					}
					if (Previous.Macro.Arguments != Macro.Arguments || Previous.bReflected != API.bReflected)
					{
						CursorSource::Fail(Macro,
						                   "inconsistent export metadata or reflection across translation units.");
					}
				}
				else
				{
					Model.APIs.push_back(std::move(API));
				}
			}
		}
		// Process all explicit markers in the unit before expanding a class, including hooks
		// with no enabled stages and private APIs whose metadata must take precedence.
		Classes.BindDefinitions(Model, Traversal, Module, Unit, Prepared.Command.Arguments, Options, FullViews);
	};

	// Only units that can see an export marker produce artifacts; parsing the
	// rest would cost minutes for an empty result.
	Progress.Advance("Select the units that reach an export marker");
	const auto Units = UnitsReachingExports(Model.Input);
	Tools::WorkflowPlan Plan;
	std::vector<Tools::TaskId> Bindings;
	const auto Capacity = Tools::TranslationUnitCapacity();
	for (const auto& Module : Model.Input.Modules)
	{
		for (const auto& Unit : Module.TranslationUnits)
		{
			if (!Units.contains(Unit))
			{
				continue;
			}
			auto Command = Plan.Add([&, Owner = &Module, File = &Unit] { return Prepare(*Owner, *File); });
			std::vector<Tools::TaskId> ScanInputs{Command.Producer()};
			// A scan retains its AST until binding consumes it. Admit the next
			// scan as soon as a slot is released, keeping diagnostics in input order.
			if (Bindings.size() >= Capacity)
			{
				ScanInputs.push_back(Bindings[Bindings.size() - Capacity]);
			}
			auto Facts = Plan.Add([&, Command] { return Analyze(Command.Get()); }, std::move(ScanInputs),
			                      Tools::TaskResource::TranslationUnit);
			// Binding writes to the shared model and resolves duplicate markers in
			// translation-unit order. Chain those writes while parsing stays parallel.
			std::vector<Tools::TaskId> BindInputs{Facts.Producer()};
			if (!Bindings.empty())
			{
				BindInputs.push_back(Bindings.back());
			}
			Bindings.push_back(Plan.Add(
			                           [&, Command, Facts]() mutable
			                           {
				                           Bind(Command.Get(), Facts.Take());
				                           return true;
			                           },
			                           std::move(BindInputs))
			                       .Producer());
		}
	}
	Plan.Run();
	// Modules without analyzed units still need a context entry for the writers.
	for (const auto& Module : Model.Input.Modules)
	{
		Model.ContextMacros.try_emplace(Module.Name);
	}
	Progress.Advance("Resolve and validate exported IDs for " + Model.Input.Target);
	Classes.Finish(Model, Clang, Options, FullViews);
	std::erase_if(Model.APIs,
	              [&](const APIExport& API) {
		              return API.bClassMember &&
		                     (ExplicitByUsr.contains(API.DeclarationUsr) || Classes.IsCallback(API.DeclarationUsr));
	              });
	std::set<std::pair<std::string, std::string>> DeclaredMembers;
	for (const auto& API : Model.APIs)
	{
		DeclaredMembers.emplace(API.Owner, API.SourceSignature);
	}
	for (auto& [Name, View] : FullViews)
	{
		View.Permissions.insert("FullView." + Model.Types.at(Name).Identity.Id);
		for (auto& API : View.Members)
		{
			if (!Classes.IsCallback(API.DeclarationUsr) && !DeclaredMembers.contains({Name, API.SourceSignature}))
			{
				API.Permissions.assign(View.Permissions.begin(), View.Permissions.end());
				Model.APIs.push_back(std::move(API));
			}
		}
	}
	ExportNames::AssignExportNames(Model, Options);
	std::sort(Model.APIs.begin(), Model.APIs.end(), [](const auto& A, const auto& B) { return A.Id < B.Id; });
	std::set<std::string> TypeIds;
	for (const auto& [Name, Type] : Model.Types)
	{
		auto Id = Type.Identity.Id;
		std::transform(Id.begin(), Id.end(), Id.begin(), [](unsigned char C) { return std::tolower(C); });
		if (!TypeIds.insert(Id).second)
		{
			throw std::runtime_error("Duplicate generated TypeId for '" + Name + "': " + Type.Identity.Id);
		}
	}
	std::map<std::string, const APIExport*> Ids;
	for (std::size_t I = 0; I < Model.APIs.size(); ++I)
	{
		auto Id = Model.APIs[I].Id;
		std::transform(Id.begin(), Id.end(), Id.begin(), [](unsigned char C) { return std::tolower(C); });
		if (const auto [Other, bInserted] = Ids.emplace(Id, &Model.APIs[I]); !bInserted)
		{
			const auto& API = Model.APIs[I];
			const auto& Previous = *Other->second;
			const bool bPreviousIsAlias = API.ExportName == API.Name && Previous.ExportName != Previous.Name;
			const auto& Source = bPreviousIsAlias ? Previous : API;
			const auto& Conflict = bPreviousIsAlias ? API : Previous;
			throw std::runtime_error(Source.NameLocation + ": error: duplicate generated ExportId '" + Id +
			                         "'. Also exported at " + Conflict.NameLocation + ".");
		}
		Model.Types.at(Model.APIs[I].Owner).APIs.push_back(I);
	}
	return Model;
}
} // namespace Mod::HeaderTool
