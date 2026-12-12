// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentBuilderModule.cpp
 * @brief Registers ModContentBuilder without starting a worker or touching
 * any content at module load.
 */
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ModContentBuilder)
