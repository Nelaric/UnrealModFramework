// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataOptionsExporter.h */
#pragma once

#include "Containers/UnrealString.h"

namespace Mod::ExportCodeGenerator
{
/// Exports the project's metadata option catalog and function redirects.
class FMetadataOptionsExporter
{
public:
	/// Hashes the configured redirect inputs for a running Editor session.
	static EXPORTCODEGENERATOR_API bool ReadRedirectConfigHash(FString& OutHash);
	/// Writes the option catalog to a project-relative or absolute path.
	static EXPORTCODEGENERATOR_API bool Export(const FString& Path, FString& OutError);
};
} // namespace Mod::ExportCodeGenerator
