// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageCommandlet.h
 * @brief Exposes development Mod packaging as an Unreal commandlet.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "Commandlets/Commandlet.h"

#include "ModPackageCommandlet.generated.h"

/// Headless Mod packaging.
UCLASS(MinimalAPI)
class UModPackageCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	/// Sets commandlet defaults.
	UModPackageCommandlet();

public:
	/** @brief Reads the request and writes a structured result for the launcher.
	 * @param Params Params supplied for the current operation.
	 * @return Exit status reported to the command caller.
	 */
	int32 Main(const FString& Params) override;
};
