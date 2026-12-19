// Copyright (c) 2026 Nelaric Contributors
#include "OutputPaths.h"

#include "Host/Files/Path.h"
#include "Analysis/Declarations/Files/DiagnosticLocation.h"

#include <filesystem>
#include <stdexcept>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

fs::path OutputPaths::CanonicalFileSystemPath(const fs::path& File)
{
	using Mod::BuildTool::Path;
	const fs::path Native = Path::FileSystemPath(File);
	std::error_code Error;
	const fs::path Canonical = fs::weakly_canonical(Native, Error);
	if (Error)
	{
		std::error_code ExistsError;
		if (fs::exists(Native, ExistsError) || ExistsError)
		{
			throw fs::filesystem_error("weakly_canonical", Native, Error);
		}
		// Windows reports access denied for some absent generated outputs.
		return Native.lexically_normal();
	}
	// MSVC strips the extended prefix from canonical paths.
	return Path::FileSystemPath(Canonical);
}

bool OutputPaths::SamePart(const fs::path& Left, const fs::path& Right)
{
	return Mod::BuildTool::Path::SamePath(Left, Right);
}

fs::path OutputPaths::CheckedPath(const fs::path& Root, const fs::path& Relative)
{
	if (Relative.empty() || Relative.is_absolute() || Relative.has_root_name())
	{
		throw std::runtime_error("Generated output paths must be relative.");
	}
	for (const fs::path& Part : Relative)
	{
		if (Part == "..")
		{
			throw std::runtime_error("Generated output paths cannot contain '..'.");
		}
	}
	const fs::path Result = CanonicalFileSystemPath(Root / Relative);
	auto Part = Result.begin();
	for (const fs::path& RootPart : Root)
	{
		if (RootPart.empty())
		{
			continue;
		}
		if (Part == Result.end() || !SamePart(*Part++, RootPart))
		{
			throw std::runtime_error("Generated output escapes its directory: " +
			                         DiagnosticLocation::QuoteDiagnosticPath(Relative));
		}
	}
	if (Part == Result.end())
	{
		throw std::runtime_error("A generated output cannot replace its root.");
	}
	return Result;
}
} // namespace Mod::HeaderTool
