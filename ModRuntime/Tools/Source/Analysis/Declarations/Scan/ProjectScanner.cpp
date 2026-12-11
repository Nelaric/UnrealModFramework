// Copyright (c) 2026 Nelaric Contributors
#include "ProjectScanner.h"

#include "Common/Files/ProjectDescriptor.h"
#include "Analysis/Declarations/Files/DiagnosticLocation.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Metadata/MetadataOptionsReader.h"
#include "Analysis/Declarations/Metadata/MetadataParser.h"
#include "Analysis/Declarations/Metadata/MetadataValidator.h"
#include "Analysis/Declarations/Project/Project.h"
#include "Analysis/Declarations/Project/ProjectReader.h"
#include "Analysis/Declarations/Project/ProjectSources.h"
#include "Analysis/Declarations/Scan/MacroScanner.h"
#include "Analysis/Declarations/Scan/ProjectScan.h"

#include "ModExportMetadataSchema.h"

#include <exception>
#include <filesystem>
#include <string>
#include <utility>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

ScanResult ScanProject(const fs::path& Input, const fs::path& OptionsFile)
{
	return ProjectScanner(Input, OptionsFile).Run();
}

ProjectScanner::ProjectScanner(const fs::path& Input, const fs::path& OptionsFile)
{
	Result.Project = ProjectReader::LoadProject(Input);
	const auto AddSource = [&](const fs::path& Root)
	{
		const auto Source = Root / "Source";
		if (fs::is_directory(Source))
		{
			Result.Project.Directories.push_back(fs::canonical(Source));
		}
	};
	AddSource(Result.Project.Root);
	for (const auto& Plugin : Tools::ProjectDescriptor::FindPlugins(Result.Project.File))
	{
		AddSource(Plugin.parent_path());
	}
	Result.SourceFiles = ProjectSources::CollectSourceFiles(Result.Project);
	const bool bHasSnapshot = fs::is_regular_file(OptionsFile);
	CatalogPath =
	    bHasSnapshot ? fs::absolute(OptionsFile) : Result.Project.Root / Mod::ExportMetadata::Schema::SnapshotPath;
	if (bHasSnapshot)
	{
		LoadOptions();
	}
}

ScanResult ProjectScanner::Run() &&
{
	for (const fs::path& SourceFile : Result.SourceFiles)
	{
		ScanFile(SourceFile);
	}
	return std::move(Result);
}

void ProjectScanner::LoadOptions()
{
	bAttemptedOptions = true;
	Options = MetadataOptionsReader::LoadMetadataOptions(Result.Project, CatalogPath);
	Result.MetadataOptions = Options->File;
}

void ProjectScanner::ScanFile(const fs::path& SourceFile)
{
	try
	{
		const std::string Source = TextFile::ReadTextFile(SourceFile);
		for (ExportMacro& Macro : MacroScanner::ScanSource(SourceFile, Source))
		{
			try
			{
				ValidateExport(Macro, Source);
			}
			catch (const std::exception& Error)
			{
				Result.Diagnostics.push_back(Error.what());
			}
			Result.Exports.push_back(std::move(Macro));
		}
	}
	catch (const std::exception& Error)
	{
		Result.Diagnostics.push_back(Error.what());
	}
}

void ProjectScanner::ValidateExport(ExportMacro& Macro, const std::string& Source)
{
	Macro.Fields = ParseMetadata(Macro, Source);
	if (!bAttemptedOptions)
	{
		try
		{
			LoadOptions();
		}
		catch (const std::exception& Error)
		{
			Result.Diagnostics.push_back(
			    DiagnosticLocation::FormatDiagnosticLocation(Macro.File, Macro.Line, Macro.Column) +
			    ": error: " + Macro.Name + ": " + Error.what());
		}
	}
	for (std::string& Error : ValidateMetadata(Macro, Options ? &*Options : nullptr, Source))
	{
		Result.Diagnostics.push_back(std::move(Error));
	}
}
} // namespace Mod::HeaderTool
