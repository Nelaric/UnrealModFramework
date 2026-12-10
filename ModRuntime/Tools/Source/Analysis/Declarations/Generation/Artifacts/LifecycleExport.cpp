// Copyright (c) 2026 Nelaric Contributors
#include "LifecycleExport.h"

#include "Analysis/Declarations/Files/TextFile.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <utility>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

std::vector<std::string> LifecycleExport::ExportedClasses(const fs::path& Source)
{
	std::vector<std::string> Classes{"ModInstance", "ModInstanceSubSystem", "ModExtensionLibrary"};
	if (fs::is_regular_file(Source / "ModBehavior.h"))
	{
		Classes.emplace_back("ModBehavior");
	}
	return Classes;
}

std::string LifecycleExport::ExportLifecycleDeclarations(const fs::path& Source, int& Version)
{
	Json Declarations = Json::object();
	for (const auto& Name : ExportedClasses(Source))
	{
		const std::string Header = TextFile::ReadTextFile(Source / (Name + ".h"));
		const std::string GeneratedInclude = "#include \"" + Name + ".generated.h\"";
		const auto Include = Header.find(GeneratedInclude);
		const auto LineEnd = Include == std::string::npos ? Include : Header.find('\n', Include);
		const auto Body = LineEnd == std::string::npos ? LineEnd : Header.find_first_not_of("\r\n", LineEnd);
		if (Body == std::string::npos || Header.size() > 1024 * 1024)
		{
			throw std::runtime_error("Invalid reflected Mod lifecycle header: " + Name);
		}
		std::string Declaration = Header.substr(Body);
		std::erase(Declaration, '\r');
		Declarations[Name] = std::move(Declaration);
	}
	const auto Behavior = Declarations.find("ModBehavior");
	Version = Behavior == Declarations.end()                                                                ? 2
	          : Behavior->get_ref<const std::string&>().find("ResolveBehaviorTarget(") != std::string::npos ? 4
	                                                                                                        : 3;
	return Json{{"format", "UMF.ModLifecycleExport"}, {"schemaVersion", Version}, {"declarations", Declarations}}.dump(
	           2) +
	       '\n';
}
} // namespace Mod::HeaderTool
