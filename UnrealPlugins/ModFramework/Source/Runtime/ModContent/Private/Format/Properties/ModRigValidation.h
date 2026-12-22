// Copyright (c) 2026 Nelaric Contributors
/** @file ModRigValidation.h
 * @brief Identifies native UE 5.6 records without UObject property tags.
 */
#pragma once

#include "ModPortableContent.h"

/// Native rig record validation without loading Control Rig or RigVM.
namespace ModContent::RigValidation
{
/// Exact native serializers whose export replaces the UObject stream.
enum class ERecord : uint8
{
	None,
	Hierarchy,
	VirtualMachine
};

/** @brief Identifies a native rig export by its full imported class.
 * @param Package Package containing the class import.
 * @param Object Export with structurally validated references.
 * @return The native protocol, or None for ordinary UObject streams.
 */
ERecord Identify(const FPortablePackage& Package, const FPortableExport& Object);

/** @brief Checks one untagged rig payload and its symbol positions.
 * @param Package Package with validated import and name indices.
 * @param Object Non-default export owned by a runtime rig.
 * @param Kind Native protocol identified from the class import.
 * @param CheckFields Inspects a bounded region of property bag fields.
 * @param Error Diagnostic on invalid counts, code or data.
 * @pre Relocations are sorted and already checked against the package.
 * @return True only when the exact record and all fixups are consumed.
 */
bool Inspect(const FPortablePackage& Package, const FPortableExport& Object, ERecord Kind,
             TFunctionRef<bool(int32, int32)> CheckFields, FString& Error);
} // namespace ModContent::RigValidation
