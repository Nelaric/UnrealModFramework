// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintMetadataExporter.h
 * @brief Exports the saved Blueprint interface inventory.
 * @details Part of the ExportCodeGenerator module.
 */
#pragma once

#include "Containers/UnrealString.h"

/// Exports the Editor metadata consumed by native declaration analysis.
namespace Mod::ExportCodeGenerator
{
/// Exports saved Blueprint declarations in the Editor and in automation.
class FBlueprintMetadataExporter
{
public:
	/** @brief Writes a deterministic snapshot of saved Blueprint exports.
	 * @pre Run on the Game Thread after saving the export content roots.
	 * @param Output Destination JSON file.
	 * @param OutError Receives a validation or write diagnostic.
	 * @return True when the snapshot and its input list have been written.
	 * @details May load assets and rejects dirty packages in export roots.
	 */
	static EXPORTCODEGENERATOR_API bool Export(const FString& Output, FString& OutError);
};
} // namespace Mod::ExportCodeGenerator
