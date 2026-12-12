// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveReader.cpp
 * @brief Shares the ModLoader parser for inspection and admission.
 */
#include "ModArchiveReader.h"

#include "ModArchiveInspection.h"

namespace Mod::Loader
{
FLoadResult InspectArchive(const FString& Path)
{
	FLoadResult Result;
	Result.Path = FPaths::ConvertRelativePathToFull(Path);
	Private::ReadArchive({TNumericLimits<double>::Max()}, Result, nullptr, nullptr, nullptr, nullptr);
	return Result;
}

bool Private::PrepareArchive(const FLoadPolicy& Policy, FPreparationBudget Budget, FLoadResult& Result,
                             FPreparedPackage& OutPackage, const TSet<FString>* MountedIds,
                             TUniquePtr<IFileHandle> SuppliedArchive)
{
	return ReadArchive(Budget, Result, MoveTemp(SuppliedArchive), &Policy, &OutPackage, MountedIds);
}
} // namespace Mod::Loader
