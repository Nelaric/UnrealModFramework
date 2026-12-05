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
	/// Writes the option catalog to a project-relative or absolute path.
	static EXPORTCODEGENERATOR_API bool Export(const FString& Path, FString& OutError);
};
} // namespace Mod::ExportCodeGenerator
