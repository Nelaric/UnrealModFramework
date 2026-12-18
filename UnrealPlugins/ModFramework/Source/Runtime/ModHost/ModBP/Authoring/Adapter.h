// Copyright (c) 2026 Nelaric Contributors
/** @file Adapter.h
 * @brief Reflected SDK classes use the same authoring contract with asset-backed entries.
 */
#pragma once

#include "Packaging/ModAuthoring.h"
#include "Packaging/ModPackageImplementations.h"

namespace Mod::Editor
{
/// Bind cooked classes after the common asset migration pass has assigned stable package paths.
class FBlueprintAuthoring final : public IModAuthoring
{
public:
	bool CollectAssets(FModAuthoringJob& Job, const TMap<FName, FString>& Migrated, FString& Error) override
	{
		return CollectModBlueprints(Migrated, Job.Classes, Job.Services, Error);
	}
};
} // namespace Mod::Editor
