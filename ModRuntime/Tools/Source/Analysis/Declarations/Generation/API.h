// Copyright (c) 2026 Nelaric Contributors
/** @file API.h
 * @brief Defines the resolved API export model consumed by code generation.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/APIParameter.h"
#include "Analysis/Declarations/Generation/APIType.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// The reflected argument name, property kind and invocation role.
struct BlueprintParameter
{
	/// Name by which this record is identified in declaration generation.
	std::string Name;
	/// Records the property class selected for the blueprint parameter.
	std::string PropertyClass;
	/// Records the role selected for the blueprint parameter.
	std::string Role;
};

/// Resolved reflection metadata for invoking a Blueprint function.
struct BlueprintFunction
{
	/// Collection of parameters tracked by the blueprint function.
	std::vector<BlueprintParameter> Parameters;
	/// Position of the index in the associated input.
	std::size_t Index = 0;
};

/// One exported member with stable identity, signature and permissions.
struct API
{
	/// Records the macro selected for the API.
	ExportMacro Macro;
	/// Module whose inputs or declarations are being processed.
	std::string Module;
	/// Owner whose lifetime or scope governs the operation.
	std::string Owner;
	/// Records the declaring type selected for the API.
	std::string DeclaringType;
	/// Name by which this record is identified in declaration generation.
	std::string Name;
	/// Records the export name selected for the API.
	std::string ExportName;
	/// Records the name location selected for the API.
	std::string NameLocation;
	/// Lookup identity of this entry in declaration generation.
	std::string Id;
	/// Version used to select the supported contract.
	std::string Version;
	/// Records the scope selected for the API.
	std::string Scope;
	/// Collection of permissions tracked by the API.
	std::vector<std::string> Permissions;
	/// Records the return selected for the API.
	APIType Return;
	/// Collection of parameters tracked by the API.
	std::vector<APIParameter> Parameters;
	/// Records the source signature selected for the API.
	std::string SourceSignature;
	/// Records the declaration usr selected for the API.
	std::string DeclarationUsr;
	/// Symbol name used for lookup in the selected image or archive.
	std::string Symbol;
	/// Records the blueprint selected for the API.
	std::optional<BlueprintFunction> Blueprint;
	/// Flag consulted when handling const in the API.
	bool bConst = false;
	/// Flag consulted when handling noexcept in the API.
	bool bNoexcept = false;
	/// Flag consulted when handling full view member in the API.
	bool bFullViewMember = false;
	/// Flag consulted when handling reflected in the API.
	bool bReflected = false;
};
} // namespace Mod::HeaderTool
