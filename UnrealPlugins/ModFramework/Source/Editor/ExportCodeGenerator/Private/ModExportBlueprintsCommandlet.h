// Copyright (c) 2026 Nelaric Contributors
/** @file ModExportBlueprintsCommandlet.h
 * @brief Runs Blueprint metadata export through the commandlet.
 * @details Part of the ExportCodeGenerator module.
 */
#pragma once

#include "Commandlets/Commandlet.h"

#include "ModExportBlueprintsCommandlet.generated.h"

/// Exports reflected API signatures from configured host Blueprint assets.
UCLASS(MinimalAPI)
class UModExportBlueprintsCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	/** @brief Initializes a mod export blueprints commandlet for the
	 * ExportCodeGenerator module.
	 */
	UModExportBlueprintsCommandlet();
	/** @brief Runs the commandlet with the arguments supplied by Unreal.
	 * @param Params Params supplied for the current operation.
	 * @return Exit status reported to the command caller.
	 */
	virtual int32 Main(const FString& Params) override;
};
