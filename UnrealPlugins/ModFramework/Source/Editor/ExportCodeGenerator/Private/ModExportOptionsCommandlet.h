// Copyright (c) 2026 Nelaric Contributors
/** @file ModExportOptionsCommandlet.h
 * @brief Runs metadata option and redirect export in automation.
 * @details Part of the ExportCodeGenerator module.
 */
#pragma once

#include "Commandlets/Commandlet.h"

#include "ModExportOptionsCommandlet.generated.h"

/// Exports resolved shared metadata choices without reading Blueprint assets.
UCLASS(MinimalAPI)
class UModExportOptionsCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	/// Initializes a noninteractive editor commandlet.
	UModExportOptionsCommandlet();

	/** @brief Writes the shared option catalog; returns nonzero on failure.
	 * @param Params Params supplied for the current operation.
	 * @return Exit status reported to the command caller.
	 */
	virtual int32 Main(const FString& Params) override;
};
