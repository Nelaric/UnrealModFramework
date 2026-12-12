// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentFormatModule.cpp
 * @brief Registers ModContentFormat without starting a worker or touching
 * any content at module load.
 */
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ModContentFormat)
