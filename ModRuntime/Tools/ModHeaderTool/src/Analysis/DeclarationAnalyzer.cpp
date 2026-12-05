// Copyright (c) 2026 Nelaric Contributors
#include "DeclarationAnalyzer.h"
#include "ModHeaderTool/src/Analysis/ExtensionBinding.h"

#include "Common/Process/BuildProgress.h"
#include "ModHeaderTool/src/Analysis/AnalysisArguments.h"
#include "ModHeaderTool/src/Analysis/ClangLibrary.h"
#include "ModHeaderTool/src/Analysis/CursorSource.h"
#include "ModHeaderTool/src/Analysis/DeclarationBinding.h"
#include "ModHeaderTool/src/Analysis/FullView.h"
#include "ModHeaderTool/src/Analysis/FullViewSelection.h"
#include "ModHeaderTool/src/Analysis/Location.h"
#include "ModHeaderTool/src/Analysis/Source.h"
#include "ModHeaderTool/src/Analysis/Traversal.h"
#include "ModHeaderTool/src/Analysis/TypeResolution.h"
#include "ModHeaderTool/src/Files/DiagnosticLocation.h"
#include "ModHeaderTool/src/Files/Path.h"
#include "ModHeaderTool/src/Files/TextFile.h"
#include "ModHeaderTool/src/Generation/API.h"
#include "ModHeaderTool/src/Generation/ExportNames.h"
#include "ModHeaderTool/src/Generation/ModuleInput.h"
#include "ModHeaderTool/src/Generation/ResolvedType.h"
#include "ModHeaderTool/src/Generation/TypeIdentity.h"
#include "ModHeaderTool/src/Metadata/MetadataOptions.h"
#include "ModHeaderTool/src/Metadata/MetadataOptionsReader.h"
#include "ModHeaderTool/src/Metadata/MetadataParser.h"
#include "ModHeaderTool/src/Metadata/MetadataValidator.h"
#include "ModHeaderTool/src/Project/Project.h"
#include "ModHeaderTool/src/Project/ProjectSources.h"
#include "ModHeaderTool/src/Scan/ExportMacro.h"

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
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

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
                                             bool bSdkContract, Tools::BuildProgress& Progress)
{
	Progress.Advance("Read project metadata for " + Input.Target);
	GenerationModel Model;
	Model.Input = std::move(Input);
	Model.bSdkContract = bSdkContract;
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
	if (Model.Input.Project.bHasConfig)
	{
		Model.Dependencies.insert(Model.Input.Project.ConfigFile);
	}
	const auto Options = MetadataOptionsReader::LoadMetadataOptions(
	    Model.Input.Project,
	    OptionsFile.empty() ? Model.Input.Project.Root / Mod::ExportMetadata::Schema::SnapshotPath : OptionsFile);
	Model.Dependencies.insert(Options.File);
	Model.Dependencies.insert(Options.Inputs.begin(), Options.Inputs.end());
	Model.Dependencies.insert(Model.Input.Project.ConfigFile);
	Model.Dependencies.insert(fs::path(Model.Input.Project.File).replace_extension(".modexport"));
	Model.Dependencies.insert(Model.Input.Project.Selection.PluginDescriptors.begin(),
	                          Model.Input.Project.Selection.PluginDescriptors.end());
	Model.ConfigRoots = Options.ConfigRoots;
	std::map<std::string, fs::path> SourcePaths;
	Project Modules = Model.Input.Project;
	if (!Model.Input.bAutoDiscoverModules)
	{
		Modules.Directories.clear();
		for (const auto& Module : Model.Input.Modules)
		{
			Modules.Directories.push_back(Module.Root);
		}
	}
	Progress.Advance("Discover C++ source files for " + Model.Input.Target);
	for (const auto& File : ProjectSources::CollectSourceFiles(Modules))
	{
		Model.Dependencies.insert(File);
		if (!TypeResolution::OwnerModule(Model.Input, File))
		{
			continue;
		}
		SourcePaths.emplace(CursorSource::Key(File), File);
	}
	Progress.Advance("Indexed " + std::to_string(SourcePaths.size()) + " C++ files in export modules");
	Progress.Advance("Read the UBT compilation database for " + Model.Input.Target);
	ClangLibrary Clang(ClangPath);
	Model.ClangVersion = Clang.String(Clang.clang_getClangVersion());
	const auto Index = Clang.clang_createIndex(0, 0);
	const auto IndexCleanup = std::shared_ptr<void>(Index, [&](void* Value) { Clang.clang_disposeIndex(Value); });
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
	std::map<std::pair<std::string, std::size_t>, std::size_t> Bound;
	std::map<std::string, FullView> FullViews;
	for (const auto& Module : Model.Input.Modules)
	{
		for (const auto& Unit : Module.TranslationUnits)
		{
			const auto Name = Module.Name + "/" + Path::PathToUtf8(Unit.lexically_relative(Module.Root));
			Progress.Advance("Prepare the UBT compile command for " + Name);
			Model.Dependencies.insert(Unit);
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
			const auto Adapted = AnalysisArguments::AnalysisCommand(Arguments, Directory, Unit, Model);
			std::vector<const char*> Argv;
			for (const auto& Arg : Adapted)
			{
				Argv.push_back(Arg.c_str());
			}
			CXTranslationUnit Tu = nullptr;
			Progress.Advance("Parse " + Name + " with libclang");
			const auto Error = Clang.clang_parseTranslationUnit2FullArgv(
			    Index, nullptr, Argv.data(), static_cast<int>(Argv.size()), nullptr, 0,
			    CXTranslationUnit_DetailedPreprocessingRecord | CXTranslationUnit_SkipFunctionBodies |
			        CXTranslationUnit_LimitSkipFunctionBodiesToPreamble,
			    &Tu);
			if (Error != CXError_Success || !Tu)
			{
				throw std::runtime_error("libclang could not parse " + DiagnosticLocation::QuoteDiagnosticPath(Unit) +
				                         "; check the locked analysis arguments.");
			}
			const auto TuCleanup = std::shared_ptr<CXTranslationUnitImpl>(
			    Tu, [&](auto* Value) { Clang.clang_disposeTranslationUnit(Value); });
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
				GenerationModel* Model;
				fs::path Directory;
				Tools::BuildProgress& Progress;
				const std::string& UnitName;
				std::size_t Count = 0;
			} Inclusion{&Clang, &Model, Directory, Progress, Name};
			Clang.clang_getInclusions(
			    Tu,
			    [](CXFile File, CXSourceLocation*, unsigned, CXClientData Data)
			    {
				    auto& Context = *static_cast<InclusionContext*>(Data);
				    const auto Name = Context.Clang->String(Context.Clang->clang_getFileName(File));
				    if (!Name.empty())
				    {
					    const auto Path = Path::PathFromUtf8(Name);
					    Context.Model->Dependencies.insert(
					        fs::weakly_canonical(Path.is_absolute() ? Path : Context.Directory / Path));
					    if (++Context.Count % 512 == 0)
					    {
						    Context.Progress.AdvanceAdditional("Collected " + std::to_string(Context.Count) +
						                                       " include dependency records for " + Context.UnitName);
					    }
				    }
			    },
			    &Inclusion);
			Progress.Advance("Scan declarations and export markers in " + Name);
			Traversal Traversal{Clang, Tu, SourcePaths, Progress, Name, {}, {}, {}, {}};
			Clang.clang_visitChildren(Clang.clang_getTranslationUnitCursor(Tu), Traversal::Visit, &Traversal);
			if (Traversal.Error)
			{
				std::rethrow_exception(Traversal.Error);
			}
			Progress.Advance("Validate the compiler target and module macros for " + Name);
			std::string Configuration =
			    Model.Input.Configuration == "DebugGame" ? "Development" : Model.Input.Configuration;
			std::transform(Configuration.begin(), Configuration.end(), Configuration.begin(),
			               [](unsigned char C) { return std::toupper(C); });
			const auto Variant = Traversal.Macros.find("UMF_MHT_TARGET_CONFIGURATION");
			const bool bVariantMatches = Variant != Traversal.Macros.end()
			                                 ? Variant->second == Model.Input.Configuration
			                                 : Model.Input.Configuration != "DebugGame";
			const auto Info = Clang.clang_getTranslationUnitTargetInfo(Tu);
			if (!Info)
			{
				throw std::runtime_error("libclang did not report a compilation target for " + Unit.string());
			}
			const auto Triple = Clang.String(Clang.clang_TargetInfo_getTriple(Info));
			Clang.clang_TargetInfo_dispose(Info);
			const auto Cpu = Triple.substr(0, Triple.find('-'));
			const auto& Arch = Model.Input.Architecture;
			const bool bSimulator = Arch.ends_with("simulator");
			const auto ExpectedCpu = Arch == "x64" ? "x86_64" : Arch == "arm64" || bSimulator ? "aarch64" : Arch;
			if ((Cpu == "arm64" ? "aarch64" : Cpu) != ExpectedCpu ||
			    (Triple.find("-apple-") != std::string::npos && Triple.ends_with("-simulator") != bSimulator))
			{
				throw std::runtime_error("Target architecture " + Arch + " does not match compiler triple " + Triple);
			}
			if (Traversal.Macros["UE_TARGET_NAME"] != Model.Input.Target ||
			    Traversal.Macros["UE_MODULE_NAME"] != "\"" + Module.Name + "\"" ||
			    Traversal.Macros["UBT_COMPILED_PLATFORM"] != Model.Input.Platform ||
			    Traversal.Macros["UE_BUILD_" + Configuration] != "1" || !bVariantMatches)
			{
				throw std::runtime_error(
				    "Compilation database does not match the declared UBT Target/module/configuration/platform: " +
				    DiagnosticLocation::QuoteDiagnosticPath(Unit));
			}
			if (const auto It = Model.ContextMacros.find(Module.Name);
			    It != Model.ContextMacros.end() && It->second != Traversal.Macros)
			{
				throw std::runtime_error("Inconsistent Target macro context in module " + Module.Name);
			}
			Model.ContextMacros[Module.Name] = std::move(Traversal.Macros);

			if (const auto Methods = Traversal.Methods.find(CursorSource::Key(Unit));
			    Methods != Traversal.Methods.end())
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
				Progress.AdvanceAdditional(
				    "Bind " + std::to_string(Expansions.size()) + " export markers in " + Module.Name + "/" +
				    Path::PathToUtf8(ExportFile.lexically_relative(Module.Root)) + " from " + Name);
				CXFile File = nullptr;
				Clang.clang_getExpansionLocation(Clang.clang_getCursorLocation(Expansions.front()), &File, nullptr,
				                                 nullptr, nullptr);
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
					Macro.Fields = MetadataParser::ParseMetadata(Macro, Source.Text);
					const auto Diagnostics = MetadataValidator::ValidateMetadata(Macro, &Options, Source.Text);
					if (!Diagnostics.empty())
					{
						std::string Message;
						for (const auto& Diagnostic : Diagnostics)
						{
							Message += Diagnostic + '\n';
						}
						throw std::runtime_error(Message);
					}
					CXCursor Candidate{};
					std::size_t Nearest = Source.Text.size() + 1;
					for (const auto Method : Methods)
					{
						const auto Start = CursorSource::ReadLocation(
						    Clang, Clang.clang_getRangeStart(Clang.clang_getCursorExtent(Method)));
						if (Start.Offset >= Macro.Offset + Macro.Length && Start.Offset < Nearest &&
						    !Start.File.empty() && CursorSource::Key(Start.File) == SourceKey)
						{
							Candidate = Method;
							Nearest = Start.Offset;
						}
					}
					if (Candidate.kind != CXCursor_CXXMethod)
					{
						CursorSource::Fail(Macro, "active marker has no supported member declaration.");
					}
					if (Macro.Name != "MOD_EXPORT_API")
					{
						BindExtension(Model, Clang, Source, std::move(Macro), Candidate);
						continue;
					}
					API API;
					try
					{
						API = DeclarationBinding::Bind(Model, Clang, Macro, Source, Candidate);
						if (std::ranges::find(Options.Choices.at("APIScopes"), API.Scope) ==
						    Options.Choices.at("APIScopes").end())
						{
							CursorSource::Fail(Macro, "Scope '" + API.Scope + "' is not enabled in APIScopes.");
						}
						API.TranslationUnit = Unit;
						const auto Definition = Clang.clang_getCursorDefinition(Candidate);
						if (Definition.kind == CXCursor_CXXMethod)
						{
							API.DefinitionFile =
							    CursorSource::ReadLocation(Clang, Clang.clang_getCursorLocation(Definition), true).File;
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
					if (const auto It = Bound.find(KeyValue); It != Bound.end())
					{
						auto& Previous = Model.APIs[It->second];
						if (!API.DefinitionFile.empty() && Previous.DefinitionFile.empty())
						{
							Previous.DefinitionFile = API.DefinitionFile;
							Previous.TranslationUnit = API.TranslationUnit;
						}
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
						Bound.emplace(KeyValue, Model.APIs.size());
						Model.APIs.push_back(std::move(API));
					}
				}
			}
		}
	}
	Progress.Advance("Resolve and validate exported IDs for " + Model.Input.Target);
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
			if (!DeclaredMembers.contains({Name, API.SourceSignature}))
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
	std::map<std::string, const API*> Ids;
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
