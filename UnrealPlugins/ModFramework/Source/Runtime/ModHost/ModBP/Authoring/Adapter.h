// Copyright (c) 2026 Nelaric Contributors
/** @file Adapter.h
 * @brief Reflected SDK classes use the same authoring contract with
 * asset-backed entries.
 */
#pragma once

#include "Packaging/ModAuthoring.h"
#include "Packaging/ModPackageImplementations.h"

namespace Mod::Editor
{
/** @brief Bind cooked classes after the common asset migration pass has
 * assigned stable package paths.
 */
class FBlueprintAuthoring final : public IModAuthoring
{
public:
	/** @brief Collect migrated Blueprint implementations and service methods.
	 * @param Error Receives a diagnostic on failure.
	 * @param Job Shared SDK inputs and declarations for this executor.
	 * @param Migrated Original package names and their cooked paths.
	 * @return True if every migrated implementation is valid.
	 */
	bool CollectAssets(FModAuthoringJob& Job, const TMap<FName, FString>& Migrated, FString& Error) override
	{
		return CollectModBlueprints(Migrated, Job.Classes, Job.Services, Error);
	}
};
} // namespace Mod::Editor
