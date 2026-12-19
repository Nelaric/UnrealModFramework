// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintMetadataExporter.h
 * @brief Exports Blueprint interfaces and the host content inventory.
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
	/** @brief Writes saved Blueprint exports and host content catalogs.
	 * @pre Run on the Game Thread after saving the export content roots.
	 * @param Output Destination JSON file.
	 * @param OutError Receives a validation or write diagnostic.
	 * @validation Rejects dirty packages and invalid Blueprint exports.
	 * HostContent::Export validates the host catalogs before writing.
	 * @return True when both inventories were written to the snapshot.
	 * @sideeffects Scans the asset registry and may load Blueprints.
	 */
	static EXPORTCODEGENERATOR_API bool Export(const FString& Output, FString& OutError);
};
} // namespace Mod::ExportCodeGenerator
