// Copyright (c) 2026 Nelaric Contributors
/** @file ModRigVMCompiler.h
 * @brief Prepares the runtime defaults of migrated RigVM classes.
 */
#pragma once

#include "CoreMinimal.h"

class UPackage;
struct FObjectSaveContextData;

/// Author-side preparation of compiled script dependencies.
namespace Mod::Editor
{
/** @brief Refreshes RigVM type references before export harvesting.
 * @param Package Fully loaded temporary Mod package.
 * @param Context Active runtime serialization context.
 * @param Error Receives the first invalid class or subobject.
 * @pre Call on the game thread before collecting package symbols.
 * @validation Checks the generated class, its default object and the
 * compiled VM. Control Rig defaults also require a local hierarchy.
 * @return True for a prepared package or one without RigVM classes.
 * @sideeffects The class defaults update their user-defined type maps.
 * @failure Discard the migrated package if preparation fails.
 */
bool PrepareRigVMDefaults(UPackage& Package, FObjectSaveContextData& Context, FString& Error);
} // namespace Mod::Editor
