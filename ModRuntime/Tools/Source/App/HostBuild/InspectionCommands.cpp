// Copyright (c) 2026 Nelaric Contributors
/** @file InspectionCommands.cpp
 * @brief Writes JSON reports for validated native artifact inspections.
 */
#include "InspectionCommands.h"

#include "App/CommandLineParser.h"
#include "Common/Hash/Hash.h"
#include "Host/Files/Path.h"
#include "HostBuild/Archive/ArchiveInspector.h"
#include "Target/Binary/BinaryInspector.h"

#include <filesystem>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
namespace Options = Tools::Options;
using Json = nlohmann::json;
using Tools::ParsedOptions;

int InspectionCommands::InspectArchive(const ParsedOptions& Arguments)
{
	const auto& Archive = Arguments.Path(Options::File);
	const auto RequiredSymbols = Arguments.TextValues(Options::Anchor);
	ArchiveInspector::ValidateHostArchive(Archive, Arguments.Text(Options::Platform),
	                                      Arguments.Text(Options::Architecture), RequiredSymbols);
	std::cout << Json({{"format", "UMF.ArchiveInspection"},
	                   {"schemaVersion", 0},
	                   {"valid", true},
	                   {"requiredSymbols", RequiredSymbols},
	                   {"library", Path::PathToUtf8(fs::canonical(Archive))},
	                   {"libraryHash", Hash::HashFile(Archive)}})
	                 .dump(2)
	          << '\n';
	return std::cout ? 0 : 1;
}

int InspectionCommands::InspectExtension(const ParsedOptions& Arguments)
{
	const auto& Image = Arguments.Path(Options::File);
	BinaryInspector::ValidateHostBinary(Image, Arguments.Text(Options::Platform), Arguments.Text(Options::Architecture),
	                                    "DynamicLibrary", "UMF_OpenGameInstanceV0");
	std::cout << Json({{"valid", true}, {"sha256", Hash::HashFile(Image)}}).dump() << '\n';
	return std::cout ? 0 : 1;
}

int InspectionCommands::InspectBinary(const ParsedOptions& Arguments)
{
	const auto& Binary = Arguments.Path(Options::File);
	const std::string_view Kind = Arguments.Text(Options::BinaryKind) == "executable" ? "Executable" : "DynamicLibrary";
	BinaryInspector::ValidateHostBinary(Binary, Arguments.Text(Options::Platform),
	                                    Arguments.Text(Options::Architecture), Kind);
	std::cout << Json({{"format", "UMF.BinaryInspection"},
	                   {"schemaVersion", 0},
	                   {"valid", true},
	                   {"binary", Path::PathToUtf8(fs::canonical(Binary))},
	                   {"contentHash", Hash::HashFile(Binary)}})
	                 .dump(2)
	          << '\n';
	return std::cout ? 0 : 1;
}
} // namespace Mod::BuildTool
