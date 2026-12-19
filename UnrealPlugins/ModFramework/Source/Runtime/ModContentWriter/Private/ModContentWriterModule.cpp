// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentWriterModule.cpp
 * @brief Registers ModContentWriter without starting a worker or touching
 * any content at module load.
 */
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ModContentWriter)
