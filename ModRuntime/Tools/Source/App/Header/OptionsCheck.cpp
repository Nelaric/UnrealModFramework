// Copyright (c) 2026 Nelaric Contributors
#include "OptionsCheck.h"

#include "Analysis/Declarations/Metadata/MetadataOptionsReader.h"
#include "Analysis/Declarations/Metadata/MetadataOptionsRefreshRequired.h"
#include "Analysis/Declarations/Project/Project.h"
#include "Analysis/Declarations/Project/ProjectReader.h"

#include <filesystem>
#include <iostream>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

int OptionsCheck::CheckOptions(const fs::path& ProjectFile, const fs::path& Snapshot)
{
	const Project Project = ProjectReader::LoadProject(ProjectFile);
	try
	{
		MetadataOptionsReader::LoadMetadataOptions(Project, Snapshot);
	}
	catch (const MetadataOptionsRefreshRequired& Error)
	{
		std::cerr << "ModTool header check-metadata-options: " << Error.Reason << '\n';
		return 2;
	}
	return 0;
}
} // namespace Mod::HeaderTool
