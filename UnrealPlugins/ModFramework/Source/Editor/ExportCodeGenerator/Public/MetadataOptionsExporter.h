// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataOptionsExporter.h
 * @brief Exports the declaration option catalog and redirects.
 * @details Part of the ExportCodeGenerator module.
 */
#pragma once

#include "Containers/UnrealString.h"

namespace Mod::ExportCodeGenerator
{
/// Exports the project's metadata option catalog and function redirects.
class FMetadataOptionsExporter
{
public:
	/** @brief Writes resolved choices and redirects for native analysis.
	 * @pre Use on the Game Thread with an existing project.
	 * @param Path JSON destination, relative to the project or absolute.
	 * @param OutError Receives a project, input or write diagnostic.
	 * @return True when the UTF-8 catalog has been written.
	 * @details The snapshot records enabled plugin and config inputs.
	 */
	static EXPORTCODEGENERATOR_API bool Export(const FString& Path, FString& OutError);
};
} // namespace Mod::ExportCodeGenerator
