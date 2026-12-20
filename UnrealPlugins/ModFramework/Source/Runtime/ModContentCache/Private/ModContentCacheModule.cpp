// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentCacheModule.cpp
 * @brief Registers ModContentCache without starting a worker or touching any
 * content at module load.
 */
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ModContentCache)
