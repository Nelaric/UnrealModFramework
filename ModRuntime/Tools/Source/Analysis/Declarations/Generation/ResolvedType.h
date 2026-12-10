// Copyright (c) 2026 Nelaric Contributors
/** @file ResolvedType.h
 * @brief Carries the C++ type information used to render a binding.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/TypeIdentity.h"

#include <cstddef>
#include <set>
#include <filesystem>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// A type declaration with resolved reflection and SDK exposure data.
struct ResolvedType
{
	/// Records the identity selected for the resolved type.
	TypeIdentity Identity;
	/// Filesystem location for declaration used by the resolved type.
	std::filesystem::path DeclarationFile;
	/// Filesystem location for reflected used by the resolved type.
	std::string ReflectedPath;
	/// Module whose inputs or declarations are being processed.
	std::string Module;
	/// Records the header include selected for the resolved type.
	std::string HeaderInclude;
	/// Records the blueprint class selected for the resolved type.
	std::string BlueprintClass;
	/// Collection of blueprint superclasses tracked by the resolved type.
	std::vector<std::string> BlueprintSuperclasses;
	/// Collection of ap is tracked by the resolved type.
	std::vector<std::size_t> APIs;
	/// Collection of method names tracked by the resolved type.
	std::set<std::string> MethodNames;
	/// Symbol name used for lookup in the selected image or archive.
	std::string Symbol;
	/// Generated signature used to check contract compatibility.
	std::string Signature;
	/// Flag consulted when handling local player subsystem in the resolved type.
	bool bLocalPlayerSubsystem = false;
	/// Flag consulted when handling world subsystem in the resolved type.
	bool bWorldSubsystem = false;
	/// Flag consulted when handling full view in the resolved type.
	bool bFullView = false;
	/// Whether the worldless operation is permitted.
	bool bAllowWorldless = false;
};
} // namespace Mod::HeaderTool
