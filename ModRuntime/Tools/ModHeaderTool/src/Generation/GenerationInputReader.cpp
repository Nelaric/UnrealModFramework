// Copyright (c) 2026 Nelaric Contributors
#include "GenerationInputReader.h"

#include "Common/Files/Path.h"
#include "ModHeaderTool/src/Files/DiagnosticLocation.h"
#include "ModHeaderTool/src/Files/TextFile.h"
#include "ModHeaderTool/src/Generation/GenerationFields.h"
#include "ModHeaderTool/src/Generation/ModuleInput.h"
#include "ModHeaderTool/src/Project/Project.h"
#include "ModHeaderTool/src/Project/ProjectReader.h"

#include <cstddef>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
std::string ResolveNativeNamespace(const GenerationInput& Input)
{
	const auto SettingsPath = Input.Project.Root / "Config/ModSDK.json";
	if (fs::is_regular_file(SettingsPath))
	{
		const auto Settings = Json::parse(TextFile::ReadTextFile(SettingsPath));
		if (Settings.contains("nativeNamespace"))
		{
			return GenerationFields::Required(Settings, "nativeNamespace");
		}
		if (Settings.contains("pluginName") && Settings.contains("sdkVersion"))
		{
			// Existing published SDKs used the project filename for public symbols.
			return Input.ProjectName;
		}
	}
	const auto Descriptor = Json::parse(TextFile::ReadTextFile(Input.Project.File));
	for (const auto& Module : Descriptor.value("Modules", Json::array()))
	{
		if (Module.value("Type", "") == "Runtime")
		{
			return GenerationFields::Required(Module, "Name");
		}
	}
	return Input.ProjectName;
}
} // namespace

GenerationInput GenerationInputReader::LoadGenerationInput(const fs::path& File)
{
	GenerationInput Result;
	Result.File = fs::canonical(File);
	const Json Document = Json::parse(TextFile::ReadTextFile(Result.File));
	if (!Document.is_object() || !Document.contains("schemaVersion") ||
	    !Document["schemaVersion"].is_number_integer() || Document.value("schemaVersion", 0) != 1 ||
	    Document.value("objectReturnPolicy", "") != "ErrorIfNull")
	{
		throw std::runtime_error("Build input requires schemaVersion 1 and objectReturnPolicy 'ErrorIfNull'.");
	}
	Result.Project = ProjectReader::LoadProject(
	    GenerationFields::Resolve(Result.File.parent_path(), GenerationFields::Required(Document, "project")));
	Result.Database =
	    GenerationFields::Resolve(Result.Project.Root, GenerationFields::Required(Document, "compilationDatabase"));
	if (Result.Database.filename() != "compile_commands.json")
	{
		throw std::runtime_error("compilationDatabase must name compile_commands.json.");
	}
	Result.ProjectName = Mod::BuildTool::Path::PathToUtf8(Result.Project.File.stem());
	GenerationFields::RequireName(Result.ProjectName);
	Result.NativeNamespace = ResolveNativeNamespace(Result);
	GenerationFields::RequireName(Result.NativeNamespace);
	Result.Target = GenerationFields::Required(Document, "target");
	Result.Platform = GenerationFields::Required(Document, "platform");
	Result.Configuration = GenerationFields::Required(Document, "configuration");
	Result.Architecture = GenerationFields::Required(Document, "architecture");
	for (const auto& Name : {Result.Target, Result.Platform, Result.Configuration, Result.Architecture})
	{
		GenerationFields::RequireName(Name);
	}
	Result.bAutoDiscoverModules = Document.value("autoDiscoverModules", false);
	Result.bStockSourceCopies = Document.value("stockSourceCopies", false);
	if (!Document.contains("modules") || !Document["modules"].is_array() ||
	    (Document["modules"].empty() && !Result.bAutoDiscoverModules))
	{
		throw std::runtime_error("Build input requires the resolved module compilation actions.");
	}
	std::set<std::string> ModuleNames;
	std::set<fs::path> Units;
	for (const auto& Item : Document["modules"])
	{
		ModuleInput Module;
		Module.Name = GenerationFields::Required(Item, "name");
		GenerationFields::RequireName(Module.Name);
		if (!ModuleNames.insert(GenerationFields::Fold(Module.Name)).second)
		{
			throw std::runtime_error("Duplicate module '" + Module.Name + "'.");
		}
		Module.Root =
		    GenerationFields::Resolve(Result.Project.Root, GenerationFields::Required(Item, "sourceDirectory"));
		if (!fs::is_directory(Module.Root) || !Item.contains("translationUnits") ||
		    !Item["translationUnits"].is_array() || Item["translationUnits"].empty())
		{
			throw std::runtime_error("Module requires a source directory and explicit translationUnits: " +
			                         Module.Name);
		}
		for (const auto& Unit : Item["translationUnits"])
		{
			const fs::path Path = GenerationFields::Resolve(Result.Project.Root, Unit.get<std::string>());
			const fs::path Relative = Path.lexically_relative(Module.Root);
			if (Relative.empty() || *Relative.begin() == ".." || !Units.insert(Path).second)
			{
				throw std::runtime_error("Translation unit must belong to exactly one module: " +
				                         DiagnosticLocation::QuoteDiagnosticPath(Path));
			}
			Module.TranslationUnits.push_back(Path);
		}
		Result.Modules.push_back(std::move(Module));
	}
	if (Document.contains("blueprintBindingModule"))
	{
		const auto& Binding = Document.at("blueprintBindingModule");
		const auto Name = GenerationFields::Required(Binding, "name");
		GenerationFields::RequireName(Name);
		const auto Root =
		    GenerationFields::Resolve(Result.Project.Root, GenerationFields::Required(Binding, "sourceDirectory"));
		Result.BlueprintBindingModule = ModuleInput{Name, Root, {}};
	}
	for (const auto& Entry : Document.value("reflection", Json::array()))
	{
		const auto Cpp = GenerationFields::Required(Entry, "cpp");
		const auto Header = GenerationFields::Resolve(Result.Project.Root, GenerationFields::Required(Entry, "file"));
		ReflectedType Type{GenerationFields::Required(Entry, "module"), GenerationFields::Required(Entry, "path"),
		                   Entry.value("legacyId", "")};
		GenerationFields::RequireName(Type.Module);
		if (!Type.Path.starts_with("/Script/" + Type.Module + ".") ||
		    (!Type.LegacyId.empty() &&
		     Type.LegacyId.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") !=
		         Type.LegacyId.npos) ||
		    !Result.Reflection.emplace(std::pair{Cpp, Header}, std::move(Type)).second)
		{
			throw std::runtime_error("Invalid or duplicate UHT identity for " + Cpp);
		}
	}
	if (Document.contains("analysisArguments"))
	{
		Result.AnalysisArguments = Document["analysisArguments"].get<std::vector<std::string>>();
	}
	Result.PathRoots.emplace("Project", Result.Project.Root);
	for (const auto& Module : Result.Modules)
	{
		Result.PathRoots.emplace("Module_" + Module.Name, Module.Root);
	}
	if (Document.contains("pathRoots"))
	{
		for (auto It = Document["pathRoots"].begin(); It != Document["pathRoots"].end(); ++It)
		{
			GenerationFields::RequireName(It.key());
			if (!Result.PathRoots
			         .emplace(It.key(), GenerationFields::Resolve(Result.Project.Root, It.value().get<std::string>()))
			         .second)
			{
				throw std::runtime_error("Duplicate path root: " + It.key());
			}
		}
	}
	return Result;
}
} // namespace Mod::HeaderTool
