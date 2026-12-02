// Copyright (c) 2026 Nelaric Contributors
/** @file ModCookInspection.h */
#pragma once

#include "Containers/UnrealString.h"

#if WITH_EDITOR
namespace Mod::Loader
{
/** @brief Checks a private build directory without registering or mounting content.
 * @param Directory The build worker's inspection directory.
 * @param Error Failure reason for the build log.
 * @return Whether the cooker produced consistent, readable content.
 */
MODLOADER_API bool InspectModCook(const FString& Directory, FString& Error);
} // namespace Mod::Loader
#endif
